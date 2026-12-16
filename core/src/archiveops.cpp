// core/src/archiveops.cpp
//
// FileJob's Compress and Extract, on libarchive (see cmake/ThirdParty.cmake).
//
// EXTRACT unpacks into a hidden folder beside the destination,
// ".~<name>.anyfile-extract", and only then puts the result in place: the
// one item if the archive held one, otherwise the folder itself, renamed after
// the archive. So a cancelled or failed extract leaves nothing behind, an
// archive of a hundred loose files cannot scatter them through the folder it
// sits in, and the result never collides with what is already there -- a name
// that is taken gets Explorer's " (2)".
//
// Every entry name is checked HERE, before libarchive sees it: a leading "/"
// or drive letter is dropped (as tar does), and a name with a ".." part is
// refused. libarchive is then given the absolute path inside the hidden
// folder, plus ARCHIVE_EXTRACT_SECURE_SYMLINKS, so nothing can be written
// through a symlink the archive itself created. Pipes and devices are not
// created; setuid and setgid bits are dropped.
//
// COMPRESS walks the same scan as copy, writes the archive under a temporary
// name beside where it will go, and renames it into place at the end.
//
// NAMES. libarchive converts names through the C library's current locale,
// and a process started with LANG unset -- any macOS app launched from Finder,
// most services -- is in the "C" locale, which has no characters past ASCII.
// There, a non-ASCII name cannot be converted, a zip silently loses the
// file, and libarchive 3.8's pax writer crashes on the NULL it gets back. So
// each job switches ITS OWN THREAD to a UTF-8 locale with uselocale() for its
// duration (Utf8Locale below) -- per thread, so nothing else in the process
// is affected -- and Qt's file names are UTF-8 on these platforms too. Windows
// takes UTF-16 names and needs none of this.
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>

#include <archive.h>
#include <archive_entry.h>

#ifndef Q_OS_WIN
#include <locale.h>
#include <sys/stat.h>
#ifdef Q_OS_MACOS
#include <xlocale.h>
#endif
#endif

#include "anyfile/archive.h"
#include "anyfile/fileop.h"
#include "anyfile/naming.h"
#include "fileop_p.h"

namespace anyfile {

namespace {

// This thread in a UTF-8 locale for as long as the object lives.
struct Utf8Locale {
#ifndef Q_OS_WIN
    locale_t loc = locale_t(0);
    locale_t prev = locale_t(0);
    Utf8Locale() {
        for (const char *name : {"C.UTF-8", "C.utf8", "en_US.UTF-8", "UTF-8"}) {
            loc = newlocale(LC_CTYPE_MASK, name, locale_t(0));
            if (loc) break;
        }
        if (loc) prev = uselocale(loc);
    }
    ~Utf8Locale() {
        if (!loc) return;
        uselocale(prev);
        freelocale(loc);
    }
    Utf8Locale(const Utf8Locale &) = delete;
    Utf8Locale &operator=(const Utf8Locale &) = delete;
#endif
};

QString errorOf(struct archive *a, const QString &fallback) {
    const char *e = archive_error_string(a);
    return e && *e ? QString::fromUtf8(e) : fallback;
}

#ifdef Q_OS_WIN
const wchar_t *w(const QString &s) { return reinterpret_cast<const wchar_t *>(s.utf16()); }
#endif

void setEntryPath(struct archive_entry *e, const QString &abs) {
#ifdef Q_OS_WIN
    archive_entry_copy_pathname_w(e, w(QDir::toNativeSeparators(abs)));
#else
    archive_entry_copy_pathname(e, QFile::encodeName(abs).constData());
#endif
}

void setEntryHardlink(struct archive_entry *e, const QString &abs) {
#ifdef Q_OS_WIN
    archive_entry_copy_hardlink_w(e, w(QDir::toNativeSeparators(abs)));
#else
    archive_entry_copy_hardlink(e, QFile::encodeName(abs).constData());
#endif
}

QString entryName(struct archive_entry *e, const char *(*utf8)(struct archive_entry *),
                  const char *(*mbs)(struct archive_entry *)) {
    if (const char *u = utf8(e)) return QString::fromUtf8(u);
    if (const char *m = mbs(e)) return QString::fromLocal8Bit(m);
    return {};
}

// An entry's name made safe to put under the extraction folder: separators
// normalised, a leading "/" or drive letter dropped, empty and "." parts
// dropped. Empty when it cannot be made safe (a ".." part).
QString safeRelative(QString name, bool *refused) {
    *refused = false;
#ifdef Q_OS_WIN
    // A backslash is a separator here whatever the archive meant by it, so it
    // is one for the check too.
    name.replace(QLatin1Char('\\'), QLatin1Char('/'));
#endif
    if (name.size() >= 2 && name.at(1) == QLatin1Char(':') && name.at(0).isLetter()) name = name.mid(2);
    QStringList kept;
    for (const QString &part : name.split(QLatin1Char('/'), Qt::SkipEmptyParts)) {
        if (part == QLatin1String(".")) continue;
        if (part == QLatin1String("..")) {
            *refused = true;
            return {};
        }
        kept << part;
    }
    return kept.join(QLatin1Char('/'));
}

// Removes a tree this job made, including folders the archive marked
// read-only.
void removeTree(const QString &root) {
#ifndef Q_OS_WIN
    QDirIterator it(root, QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System,
                    QDirIterator::Subdirectories);
    QFile::setPermissions(root, QFile::permissions(root) | QFileDevice::WriteOwner |
                                    QFileDevice::ExeOwner | QFileDevice::ReadOwner);
    while (it.hasNext()) {
        const QString d = it.next();
        if (QFileInfo(d).isSymLink()) continue;
        QFile::setPermissions(d, QFile::permissions(d) | QFileDevice::WriteOwner |
                                     QFileDevice::ExeOwner | QFileDevice::ReadOwner);
    }
#endif
    QDir(root).removeRecursively();
}

// rename(2) of a directory into a different parent needs write permission on
// the directory itself (its ".." changes). An archive's read-only top folder
// is made writable for the move and put back.
bool moveInto(const QString &from, const QString &to) {
#ifndef Q_OS_WIN
    struct stat st;
    const QByteArray f = QFile::encodeName(from);
    if (::lstat(f.constData(), &st) == 0 && S_ISDIR(st.st_mode) && !(st.st_mode & S_IWUSR)) {
        ::chmod(f.constData(), st.st_mode | S_IWUSR);
        const bool ok = QDir().rename(from, to);
        ::chmod(QFile::encodeName(ok ? to : from).constData(), st.st_mode & 07777);
        return ok;
    }
#endif
    return QDir().rename(from, to);
}

QString uniqueIn(const QString &dir, const QString &name, bool isDir) {
    return pathExists(QDir(dir).filePath(name)) ? keepBothName(dir, name, isDir) : name;
}

// A plain compressed file, not a tar: libarchive's raw format reads it as one
// entry with no name, which is given the archive's stem.
bool isSingleCompressedFile(const QString &fileName) {
    const QString n = fileName.toLower();
    if (n.contains(QLatin1String(".tar.")) || n.endsWith(QLatin1String(".tgz")) ||
        n.endsWith(QLatin1String(".tbz2")) || n.endsWith(QLatin1String(".tbz")) ||
        n.endsWith(QLatin1String(".txz")) || n.endsWith(QLatin1String(".tzst")) ||
        n.endsWith(QLatin1String(".tlz")))
        return false;
    for (const char *s : {".gz", ".bz2", ".xz", ".zst", ".lz", ".lzma", ".z"})
        if (n.endsWith(QLatin1String(s))) return true;
    return false;
}

}  // namespace

// --- extract --------------------------------------------------------------------

void FileJob::runExtract() {
    const Utf8Locale utf8;
    Q_UNUSED(utf8);  // empty on Windows
    m_progress.phase = JobProgress::Working;
    m_progress.itemsTotal = 0;  // not known until each archive has been read
    QStringList archives;
    for (const QString &raw : m_sources) {
        const QString src = QDir::cleanPath(QFileInfo(raw).absoluteFilePath());
        if (!QFileInfo(src).isFile()) {
            addError(src, QStringLiteral("The archive no longer exists"));
            continue;
        }
        archives << src;
        m_progress.bytesTotal += QFileInfo(src).size();
    }
    emitProgress(true);
    qint64 done = 0;
    for (const QString &a : archives) {
        if (!checkpoint()) return;
        if (!extractOne(a, done)) return;
        done += QFileInfo(a).size();
        m_progress.bytesDone = done;
        emitProgress(false);
    }
}

bool FileJob::extractOne(const QString &src, qint64 doneBefore) {
    const QFileInfo sfi(src);
    const QString target =
        m_dest.isEmpty() ? sfi.absolutePath() : QDir::cleanPath(QFileInfo(m_dest).absoluteFilePath());
    if (!QFileInfo(target).isDir()) {
        addError(target, QStringLiteral("The destination folder does not exist"));
        return true;
    }
    const QString stem = archiveStem(sfi.fileName());
    // The hidden work folder. Its name is cut short enough to stay within
    // the 255-byte limit whatever the archive is called.
    QString shortStem = stem;
    while (QFile::encodeName(shortStem).size() > 180) shortStem.chop(1);
    QString work = QDir(target).filePath(QStringLiteral(".~%1.anyfile-extract").arg(shortStem));
    for (int n = 2; pathExists(work); ++n)
        work = QDir(target).filePath(QStringLiteral(".~%1 (%2).anyfile-extract").arg(shortStem).arg(n));
    if (!QDir().mkpath(work)) {
        addError(target, QStringLiteral("Could not create a folder here to extract into"));
        return true;
    }
    // Its real path, with every symlink on the way resolved. libarchive's
    // ARCHIVE_EXTRACT_SECURE_SYMLINKS checks each component of the absolute
    // path it is given, so a destination reached through a link -- macOS's
    // /tmp and /var are both links into /private -- would refuse every entry.
    // Resolved, the only links it can meet are ones the archive made, which
    // is what the check is for.
    if (const QString real = QFileInfo(work).canonicalFilePath(); !real.isEmpty()) work = real;

    struct archive *a = archive_read_new();
    archive_read_support_filter_all(a);
    archive_read_support_format_all(a);
    const bool raw = isSingleCompressedFile(sfi.fileName());
    if (raw) archive_read_support_format_raw(a);

    struct archive *disk = archive_write_disk_new();
    int flags = ARCHIVE_EXTRACT_TIME | ARCHIVE_EXTRACT_PERM | ARCHIVE_EXTRACT_XATTR |
                ARCHIVE_EXTRACT_SECURE_SYMLINKS | ARCHIVE_EXTRACT_SECURE_NODOTDOT;
#ifdef Q_OS_MACOS
    // Finder metadata a Mac-made zip carries in __MACOSX/._ entries, which
    // libarchive's zip reader folds into the entries they describe.
    flags |= ARCHIVE_EXTRACT_MAC_METADATA;
#endif
    archive_write_disk_set_options(disk, flags);

    const auto finish = [&](bool keepWork) {
        archive_read_free(a);
        archive_write_free(disk);
        if (!keepWork) removeTree(work);
    };

#ifdef Q_OS_WIN
    int r = archive_read_open_filename_w(a, w(QDir::toNativeSeparators(src)), 64 * 1024);
#else
    int r = archive_read_open_filename(a, QFile::encodeName(src).constData(), 64 * 1024);
#endif
    if (r != ARCHIVE_OK) {
        addError(src, errorOf(a, QStringLiteral("The archive could not be opened")));
        finish(false);
        return true;
    }

    int written = 0;
    bool fatal = false;
    bool reportedEncrypted = false;
    for (;;) {
        if (!checkpoint()) {
            finish(false);
            return false;
        }
        struct archive_entry *e = nullptr;
        r = archive_read_next_header(a, &e);
        if (r == ARCHIVE_EOF) break;
        if (r == ARCHIVE_RETRY) continue;
        if (r < ARCHIVE_WARN) {
            if (archive_read_has_encrypted_entries(a) > 0 && !reportedEncrypted)
                addError(src, QStringLiteral("The archive is password-protected, which AnyFile "
                                             "cannot open yet"));
            else
                addError(src, errorOf(a, QStringLiteral("The archive is damaged")));
            fatal = true;
            break;
        }

        QString name = raw ? stem
                           : entryName(e, &archive_entry_pathname_utf8, &archive_entry_pathname);
        bool refused = false;
        const QString rel = safeRelative(name, &refused);
        const auto skipEntry = [&](const QString &why) {
            if (!why.isEmpty()) addError(QStringLiteral("%1: %2").arg(src, name), why);
            archive_read_data_skip(a);
        };
        if (refused) {
            skipEntry(QStringLiteral("Skipped: the name points outside the destination"));
            continue;
        }
        if (rel.isEmpty()) {
            skipEntry(QString());
            continue;
        }
#ifndef Q_OS_MACOS
        // A Mac-made zip's resource forks. Finder never shows them, and as
        // loose files anywhere else they are noise.
        if (rel == QLatin1String("__MACOSX") ||
            rel.startsWith(QLatin1String("__MACOSX/"), Qt::CaseInsensitive)) {
            skipEntry(QString());
            continue;
        }
#endif
        if (archive_entry_is_encrypted(e)) {
            if (!reportedEncrypted)
                addError(src, QStringLiteral("The archive is password-protected, which AnyFile "
                                             "cannot open yet"));
            reportedEncrypted = true;
            skipEntry(QString());
            continue;
        }

        const auto type = archive_entry_filetype(e);  // __LA_MODE_T: no mode_t on MSVC
        const char *hard = archive_entry_hardlink(e);
        if (!hard && type != AE_IFREG && type != AE_IFDIR && type != AE_IFLNK) {
            skipEntry(QStringLiteral("Skipped: pipes, sockets and devices are not created"));
            continue;
        }
        if (hard) {
            bool hardRefused = false;
            const QString hrel = safeRelative(
                entryName(e, &archive_entry_hardlink_utf8, &archive_entry_hardlink), &hardRefused);
            if (hardRefused || hrel.isEmpty()) {
                skipEntry(QStringLiteral("Skipped: a link that points outside the destination"));
                continue;
            }
            setEntryHardlink(e, work + QLatin1Char('/') + hrel);
        }

        const QString full = work + QLatin1Char('/') + rel;
        setEntryPath(e, full);
        archive_entry_set_perm(e, archive_entry_perm(e) & 01777);  // no setuid/setgid
        m_progress.current = full;

        r = archive_write_header(disk, e);
        if (r < ARCHIVE_WARN) {
            addError(full, errorOf(disk, QStringLiteral("Could not be extracted")));
            archive_read_data_skip(a);
            if (r == ARCHIVE_FATAL) {
                fatal = true;
                break;
            }
            continue;
        }
        if (archive_entry_size(e) > 0 || !archive_entry_size_is_set(e)) {
            const void *buf = nullptr;
            size_t size = 0;
            la_int64_t offset = 0;
            for (;;) {
                if (!checkpoint()) {
                    finish(false);
                    return false;
                }
                r = archive_read_data_block(a, &buf, &size, &offset);
                if (r == ARCHIVE_EOF) break;
                if (r < ARCHIVE_WARN) {
                    addError(full, errorOf(a, QStringLiteral("The archive is damaged")));
                    fatal = r == ARCHIVE_FATAL;
                    break;
                }
                if (archive_write_data_block(disk, buf, size, offset) < ARCHIVE_WARN) {
                    addError(full, errorOf(disk, QStringLiteral("Write failed")));
                    break;
                }
                m_progress.bytesDone = doneBefore + archive_filter_bytes(a, -1);
                emitProgress(false);
            }
        }
        if (archive_write_finish_entry(disk) < ARCHIVE_WARN)
            addError(full, errorOf(disk, QStringLiteral("Could not be finished")));
        ++written;
        ++m_progress.itemsDone;
        emitProgress(false);
        if (fatal) break;
    }

    // Folder times and modes are applied here, deepest first, after their
    // contents -- libarchive defers them for exactly this.
    if (archive_write_close(disk) < ARCHIVE_WARN)
        addError(src, errorOf(disk, QStringLiteral("Could not finish extracting")));

    if (written == 0) {
        finish(false);
        return true;
    }
    finish(true);

    // In place. One item at the top: that item. Anything else: the folder.
    const QStringList top = QDir(work).entryList(
        QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
    if (top.isEmpty()) {
        removeTree(work);
        return true;
    }
    if (!m_intoFolder && top.size() == 1) {
        const QString item = work + QLatin1Char('/') + top.first();
        const bool isDir = QFileInfo(item).isDir() && !QFileInfo(item).isSymLink();
        const QString final = QDir(target).filePath(uniqueIn(target, top.first(), isDir));
        if (moveInto(item, final)) {
            QDir().rmdir(work);
            m_result.created.append(final);
        } else {
            addError(item, QStringLiteral("Extracted, but could not be moved into place"));
        }
        return true;
    }
    const QString final = QDir(target).filePath(uniqueIn(target, stem, true));
    if (QDir().rename(work, final))
        m_result.created.append(final);
    else
        addError(work, QStringLiteral("Extracted, but could not be renamed to \"%1\"").arg(stem));
    return true;
}

// --- compress -------------------------------------------------------------------

void FileJob::runCompress() {
    const Utf8Locale utf8;
    Q_UNUSED(utf8);  // empty on Windows
    const QString destDir = QDir::cleanPath(QFileInfo(m_dest).absoluteFilePath());
    if (!QFileInfo(destDir).isDir()) {
        addError(destDir, QStringLiteral("The destination folder does not exist"));
        return;
    }
    if (m_tops.isEmpty()) return;
    QStringList scanned;
    for (const Top &t : m_tops) scanned << t.source;
    const QString base = m_archiveName.isEmpty() ? defaultArchiveBase(scanned) : m_archiveName;
    const QString suffix = archiveSuffix(m_format);
    const QString tmp = QDir(destDir).filePath(detail::partName(base + suffix));
    if (pathExists(tmp)) QFile::remove(tmp);

    struct archive *a = archive_write_new();
    switch (m_format) {
    case ArchiveFormat::Zip:
        archive_write_set_format_zip(a);
        // Names marked as UTF-8 in the zip, which is what Explorer, Finder
        // and Info-ZIP all read correctly.
        archive_write_set_options(a, "zip:hdrcharset=UTF-8");
        break;
    case ArchiveFormat::TarGz:
    case ArchiveFormat::TarXz:
    case ArchiveFormat::TarZst:
        // pax_restricted: plain ustar headers, with pax extensions only for
        // what ustar cannot hold (long or non-ASCII names, big files, xattrs).
        archive_write_set_format_pax_restricted(a);
        if (m_format == ArchiveFormat::TarGz) archive_write_add_filter_gzip(a);
        if (m_format == ArchiveFormat::TarXz) archive_write_add_filter_xz(a);
        if (m_format == ArchiveFormat::TarZst) archive_write_add_filter_zstd(a);
        break;
    }

#ifdef Q_OS_WIN
    int r = archive_write_open_filename_w(a, w(QDir::toNativeSeparators(tmp)));
#else
    int r = archive_write_open_filename(a, QFile::encodeName(tmp).constData());
#endif
    if (r != ARCHIVE_OK) {
        addError(tmp, errorOf(a, QStringLiteral("The archive could not be created")));
        archive_write_free(a);
        return;
    }

    struct archive *disk = archive_read_disk_new();
    archive_read_disk_set_standard_lookup(disk);
    bool failed = false;

    const auto abandon = [&] {
        archive_write_free(a);  // closes the file without finishing it
        archive_read_free(disk);
        QFile::remove(tmp);
    };

    for (const Top &top : m_tops) {
        const QString topName = QFileInfo(top.source).fileName();
        for (const Entry &en : top.entries) {
            if (!checkpoint()) {
                abandon();
                return;
            }
            m_progress.current = en.source;
            if (en.isSpecial) {
                addError(en.source, QStringLiteral("Skipped: pipes, sockets and devices are not archived"));
                ++m_progress.itemsDone;
                continue;
            }
            struct archive_entry *e = archive_entry_new();
#ifdef Q_OS_WIN
            archive_entry_copy_sourcepath_w(e, w(QDir::toNativeSeparators(en.source)));
#else
            archive_entry_copy_sourcepath(e, QFile::encodeName(en.source).constData());
#endif
            if (archive_read_disk_entry_from_file(disk, e, -1, nullptr) < ARCHIVE_WARN) {
                addError(en.source, errorOf(disk, QStringLiteral("Could not be read")));
                archive_entry_free(e);
                ++m_progress.itemsDone;
                skipBytes(en.size);
                continue;
            }
            const QString inArchive = en.rel.isEmpty() ? topName : topName + QLatin1Char('/') + en.rel;
            archive_entry_set_pathname_utf8(e, inArchive.toUtf8().constData());
            // Should the locale above not exist on this system, the name
            // cannot be converted, and libarchive must not be handed an entry
            // without one: the bytes go in as they are.
            if (!archive_entry_pathname(e))
                archive_entry_copy_pathname(e, inArchive.toUtf8().constData());
#ifndef Q_OS_WIN
            if (en.isLink) {
                // The link text as written, as UTF-8 rather than in the
                // process locale.
                QByteArray text(4096, '\0');
                const ssize_t n = ::readlink(QFile::encodeName(en.source).constData(), text.data(),
                                             size_t(text.size()) - 1);
                if (n >= 0) {
                    text.truncate(qsizetype(n));
                    archive_entry_set_symlink_utf8(e, text.constData());
                }
            }
#endif
            r = archive_write_header(a, e);
            if (r < ARCHIVE_WARN) {
                addError(en.source, errorOf(a, QStringLiteral("Could not be added")));
                archive_entry_free(e);
                if (r == ARCHIVE_FATAL) {
                    failed = true;
                    break;
                }
                ++m_progress.itemsDone;
                skipBytes(en.size);
                continue;
            }
            if (!en.isDir && !en.isLink && archive_entry_size(e) > 0) {
                QFile in(en.source);
                if (!in.open(QIODevice::ReadOnly)) {
                    addError(en.source, in.errorString());
                    failed = true;  // the header promised bytes that cannot come
                } else {
                    QByteArray buf;
                    buf.resize(qsizetype(m_chunk));
                    qint64 total = 0;
                    const qint64 want = archive_entry_size(e);
                    while (total < want) {
                        if (!checkpoint()) {
                            archive_entry_free(e);
                            abandon();
                            return;
                        }
                        const qint64 n = in.read(buf.data(), qMin<qint64>(m_chunk, want - total));
                        if (n <= 0) break;
                        if (archive_write_data(a, buf.constData(), size_t(n)) < 0) {
                            addError(en.source, errorOf(a, QStringLiteral("Write failed")));
                            failed = true;
                            break;
                        }
                        total += n;
                        m_progress.bytesDone += n;
                        emitProgress(false);
                    }
                    if (!failed && total < want) {
                        // Shrank since the scan. The header said `want` bytes;
                        // an archive short of them is corrupt, so this one is
                        // abandoned rather than finished.
                        addError(en.source, QStringLiteral("Changed while it was being compressed"));
                        failed = true;
                    }
                    m_progress.bytesDone += qMax<qint64>(0, en.size - total);
                }
            }
            archive_entry_free(e);
            ++m_progress.itemsDone;
            emitProgress(false);
            if (failed) break;
        }
        if (failed) break;
    }

    if (failed) {
        abandon();
        return;
    }
    // close() is where the last compressed block and the zip's central
    // directory are written, and so where a full disk shows up.
    if (archive_write_close(a) != ARCHIVE_OK) {
        addError(tmp, errorOf(a, QStringLiteral("The archive could not be finished")));
        abandon();
        return;
    }
    archive_write_free(a);
    archive_read_free(disk);

    const QString final = QDir(destDir).filePath(uniqueIn(destDir, base + suffix, false));
    if (!QDir().rename(tmp, final)) {
        QFile::remove(tmp);
        addError(final, QStringLiteral("The archive could not be renamed into place"));
        return;
    }
    m_result.created.append(final);
}

}  // namespace anyfile
