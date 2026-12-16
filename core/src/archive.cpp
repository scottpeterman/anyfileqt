// core/src/archive.cpp -- the naming rules in anyfile/archive.h.
#include "anyfile/archive.h"

#include <QFileInfo>

namespace anyfile {

namespace {

// Longest first, so ".tar.gz" wins over ".gz".
const QStringList &compoundSuffixes() {
    static const QStringList s = {".tar.gz", ".tar.bz2", ".tar.xz", ".tar.zst", ".tar.lz",
                                  ".tar.lzma", ".tar.z", ".tgz",   ".tbz2",    ".tbz",
                                  ".txz",     ".tzst",    ".tlz"};
    return s;
}

const QStringList &plainSuffixes() {
    static const QStringList s = {".zip", ".7z",  ".rar", ".tar", ".gz",  ".bz2", ".xz",
                                  ".zst", ".lz",  ".lzma", ".z",  ".iso", ".cab", ".cpio",
                                  ".xar", ".lzh", ".lha", ".jar"};
    return s;
}

}  // namespace

QString archiveSuffix(ArchiveFormat f) {
    switch (f) {
    case ArchiveFormat::Zip: return QStringLiteral(".zip");
    case ArchiveFormat::TarGz: return QStringLiteral(".tar.gz");
    case ArchiveFormat::TarXz: return QStringLiteral(".tar.xz");
    case ArchiveFormat::TarZst: return QStringLiteral(".tar.zst");
    }
    return {};
}

bool isArchiveFile(const QString &path) {
    const QString n = QFileInfo(path).fileName().toLower();
    for (const QString &s : compoundSuffixes())
        if (n.endsWith(s) && n.size() > s.size()) return true;
    for (const QString &s : plainSuffixes())
        if (n.endsWith(s) && n.size() > s.size()) return true;
    return false;
}

QString archiveStem(const QString &fileName) {
    const QString lower = fileName.toLower();
    for (const QString &s : compoundSuffixes())
        if (lower.endsWith(s) && lower.size() > s.size()) return fileName.left(fileName.size() - s.size());
    for (const QString &s : plainSuffixes())
        if (lower.endsWith(s) && lower.size() > s.size()) return fileName.left(fileName.size() - s.size());
    const int dot = fileName.lastIndexOf(QLatin1Char('.'));
    return dot > 0 ? fileName.left(dot) : fileName;
}

QString defaultArchiveBase(const QStringList &sources) {
    if (sources.size() != 1) return QStringLiteral("Archive");
    const QFileInfo fi(sources.first());
    if (fi.isDir() && !fi.isSymLink()) return fi.fileName().isEmpty() ? QStringLiteral("Archive") : fi.fileName();
    const QString n = fi.fileName();
    if (isArchiveFile(n)) return archiveStem(n);
    const int dot = n.lastIndexOf(QLatin1Char('.'));
    return dot > 0 ? n.left(dot) : n;
}

}  // namespace anyfile
