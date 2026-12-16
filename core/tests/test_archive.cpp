// core/tests/test_archive.cpp
//
// Compress and Extract. The naming rules everywhere; on POSIX, every format
// Compress creates round-trips the hostile tree from treefixtures.h with an
// identical snapshot, hostile archives built here with libarchive are
// extracted without anything landing outside the destination, and cancelling
// either job leaves nothing behind.
#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <archive.h>
#include <archive_entry.h>

#include <functional>

#include "anyfile/archive.h"
#include "anyfile/fileop.h"
#include "fixtures.h"
#include "harness.h"
#include "treefixtures.h"

using namespace anyfile;

TEST(archive_names) {
    CHECK_EQ(archiveStem("photos.tar.gz"), QString("photos"));
    CHECK_EQ(archiveStem("Photos.TGZ"), QString("Photos"));
    CHECK_EQ(archiveStem("notes.txt.gz"), QString("notes.txt"));
    CHECK_EQ(archiveStem("site.zip"), QString("site"));
    CHECK_EQ(archiveStem("v1.2.tar.zst"), QString("v1.2"));
    CHECK(isArchiveFile("/x/a.7z"));
    CHECK(isArchiveFile("/x/a.tar.xz"));
    CHECK(isArchiveFile("/x/B.RAR"));
    CHECK(!isArchiveFile("/x/report.docx"));
    CHECK(!isArchiveFile("/x/.zip"));
    CHECK_EQ(archiveSuffix(ArchiveFormat::TarZst), QString(".tar.zst"));

    QTemporaryDir t;
    fx::put(t.path() + "/report.final.txt", "r");
    QDir().mkpath(t.path() + "/Site v2");
    CHECK_EQ(defaultArchiveBase({t.path() + "/report.final.txt"}), QString("report.final"));
    CHECK_EQ(defaultArchiveBase({t.path() + "/Site v2"}), QString("Site v2"));
    CHECK_EQ(defaultArchiveBase({t.path() + "/report.final.txt", t.path() + "/Site v2"}),
             QString("Archive"));
}

#ifndef Q_OS_WIN
using namespace tf;

namespace {

struct Done {
    JobResult r;
    QStringList errors;
};

Done compress(const QStringList &src, const QString &dir, ArchiveFormat f,
              const QString &name = QString()) {
    FileJob job(OpKind::Compress, src, dir);
    job.setArchiveFormat(f);
    job.setArchiveName(name);
    job.setChunkSize(4096);
    job.run();
    Done d{job.result(), {}};
    for (const JobError &e : d.r.errors) d.errors << e.path + ": " + e.message;
    return d;
}

Done extract(const QStringList &archives, const QString &dir = QString(), bool intoFolder = false) {
    FileJob job(OpKind::Extract, archives, dir);
    job.setExtractIntoFolder(intoFolder);
    job.run();
    Done d{job.result(), {}};
    for (const JobError &e : d.r.errors) d.errors << e.path + ": " + e.message;
    return d;
}

// Writes an archive entry by entry, for archives Compress would never make.
struct Writer {
    struct archive *a = archive_write_new();
    explicit Writer(const QString &path, std::function<void(struct archive *)> format) {
        format(a);
        archive_write_open_filename(a, QFile::encodeName(path).constData());
    }
    void file(const char *name, const QByteArray &data, unsigned mode = 0644) {
        struct archive_entry *e = archive_entry_new();
        archive_entry_set_pathname(e, name);
        archive_entry_set_filetype(e, AE_IFREG);
        archive_entry_set_perm(e, mode);
        archive_entry_set_size(e, data.size());
        archive_write_header(a, e);
        archive_write_data(a, data.constData(), size_t(data.size()));
        archive_entry_free(e);
    }
    void dir(const char *name) {
        struct archive_entry *e = archive_entry_new();
        archive_entry_set_pathname(e, name);
        archive_entry_set_filetype(e, AE_IFDIR);
        archive_entry_set_perm(e, 0755);
        archive_write_header(a, e);
        archive_entry_free(e);
    }
    void link(const char *name, const char *target) {
        struct archive_entry *e = archive_entry_new();
        archive_entry_set_pathname(e, name);
        archive_entry_set_filetype(e, AE_IFLNK);
        archive_entry_set_perm(e, 0777);
        archive_entry_set_symlink(e, target);
        archive_write_header(a, e);
        archive_entry_free(e);
    }
    void hardlink(const char *name, const char *target) {
        struct archive_entry *e = archive_entry_new();
        archive_entry_set_pathname(e, name);
        archive_entry_set_filetype(e, AE_IFREG);
        archive_entry_set_perm(e, 0644);
        archive_entry_set_hardlink(e, target);
        archive_write_header(a, e);
        archive_entry_free(e);
    }
    ~Writer() {
        archive_write_close(a);
        archive_write_free(a);
    }
};

auto tarGz = [](struct archive *a) {
    archive_write_set_format_pax_restricted(a);
    archive_write_add_filter_gzip(a);
};
auto zip = [](struct archive *a) { archive_write_set_format_zip(a); };

QStringList visible(const QString &dir) { return fx::names(dir); }

void roundTrip(ArchiveFormat f) {
    Scratch t;
    const QString src = t.path() + "/src/tree";
    buildTree(src, 30);
    QDir().mkpath(t.path() + "/arc");
    QDir().mkpath(t.path() + "/out");
    const Snapshot before = snap(src);

    const Done c = compress({src}, t.path() + "/arc", f);
    CHECK_EQ(c.errors, QStringList());
    const QString archive = t.path() + "/arc/tree" + archiveSuffix(f);
    CHECK_EQ(c.r.created, QStringList{archive});
    CHECK_EQ(visible(t.path() + "/arc"), QStringList{"tree" + archiveSuffix(f)});

    const Done x = extract({archive}, t.path() + "/out");
    CHECK_EQ(x.errors, QStringList());
    CHECK_EQ(x.r.created, QStringList{t.path() + "/out/tree"});  // one top item: no wrapper folder
    CHECK_EQ(diff(before, snap(t.path() + "/out/tree")), QStringList());
    CHECK_EQ(visible(t.path() + "/out"), QStringList{"tree"});  // no work folder left
}

}  // namespace

TEST(archive_zip_round_trip_is_identical) { roundTrip(ArchiveFormat::Zip); }
TEST(archive_tar_gz_round_trip_is_identical) { roundTrip(ArchiveFormat::TarGz); }
TEST(archive_tar_xz_round_trip_is_identical) { roundTrip(ArchiveFormat::TarXz); }
TEST(archive_tar_zst_round_trip_is_identical) { roundTrip(ArchiveFormat::TarZst); }

TEST(archive_compress_names_like_explorer) {
    Scratch t;
    const QString d = t.path();
    fx::put(d + "/report.txt", "r");
    fx::put(d + "/notes.md", "n");
    CHECK_EQ(compress({d + "/report.txt"}, d, ArchiveFormat::Zip).r.created,
             QStringList{d + "/report.zip"});
    CHECK_EQ(compress({d + "/report.txt"}, d, ArchiveFormat::Zip).r.created,
             QStringList{d + "/report (2).zip"});
    CHECK_EQ(compress({d + "/report.txt", d + "/notes.md"}, d, ArchiveFormat::TarGz).r.created,
             QStringList{d + "/Archive.tar.gz"});
    CHECK_EQ(compress({d + "/notes.md"}, d, ArchiveFormat::Zip, "Chosen").r.created,
             QStringList{d + "/Chosen.zip"});
}

TEST(archive_compress_skips_a_pipe_and_finishes) {
    Scratch t;
    const QString src = t.path() + "/src";
    fx::put(src + "/a.txt", "a");
    CHECK_EQ(::mkfifo(enc(src + "/pipe").constData(), 0644), 0);
    const Done c = compress({src}, t.path(), ArchiveFormat::Zip);
    CHECK_EQ(c.errors.size(), 1);
    CHECK(fx::exists(t.path() + "/src.zip"));
    const Done x = extract({t.path() + "/src.zip"}, t.path() + "/src", false);  // into src: "src (2)"
    CHECK_EQ(x.errors, QStringList());
    CHECK_EQ(fx::get(t.path() + "/src/src/a.txt"), QByteArray("a"));
}

TEST(archive_extract_here_follows_archive_utility) {
    Scratch t;
    const QString d = t.path();
    {
        Writer w(d + "/loose.zip", zip);
        w.file("one.txt", "1");
        w.file("two.txt", "2");
    }
    {
        Writer w(d + "/single.tar.gz", tarGz);
        w.dir("project/");
        w.file("project/readme.md", "r");
    }
    // Several items at the top: a folder named after the archive.
    CHECK_EQ(extract({d + "/loose.zip"}).r.created, QStringList{d + "/loose"});
    CHECK_EQ(visible(d + "/loose"), (QStringList{"one.txt", "two.txt"}));
    // Again: that name is taken, so " (2)".
    CHECK_EQ(extract({d + "/loose.zip"}).r.created, QStringList{d + "/loose (2)"});
    // One folder at the top: it, not a folder around it.
    CHECK_EQ(extract({d + "/single.tar.gz"}).r.created, QStringList{d + "/project"});
    CHECK_EQ(fx::get(d + "/project/readme.md"), QByteArray("r"));
    // "Extract to single/" asks for the folder whatever is inside.
    CHECK_EQ(extract({d + "/single.tar.gz"}, QString(), true).r.created, QStringList{d + "/single"});
    CHECK_EQ(fx::get(d + "/single/project/readme.md"), QByteArray("r"));
    // Never anything hidden left behind.
    for (const QString &n : fx::names(d)) CHECK(!n.contains("anyfile-extract"));
}

TEST(archive_extract_into_a_folder_reached_through_a_symlink) {
    // macOS's /tmp and /var are symlinks into /private, and any user folder
    // can be reached through one. The protection against writing through
    // symlinks must only apply to links the ARCHIVE made, not to the path
    // leading to the destination.
    Scratch t;
    QDir().mkpath(t.path() + "/real/dest");
    CHECK(QFile::link(t.path() + "/real", t.path() + "/via"));
    {
        Writer w(t.path() + "/real/dest/pack.zip", zip);
        w.dir("pack/");
        w.file("pack/a.txt", "a");
    }
    const Done x = extract({t.path() + "/via/dest/pack.zip"});
    CHECK_EQ(x.errors, QStringList());
    CHECK_EQ(x.r.created, QStringList{t.path() + "/via/dest/pack"});
    CHECK_EQ(fx::get(t.path() + "/real/dest/pack/a.txt"), QByteArray("a"));
}

TEST(archive_extract_keeps_everything_inside_the_destination) {
    Scratch t;
    const QString d = t.path() + "/dest";
    const QString outside = t.path() + "/outside";
    QDir().mkpath(d);
    QDir().mkpath(outside);
    const QString evil = d + "/evil.tar.gz";
    {
        Writer w(evil, tarGz);
        w.file("../escaped.txt", "x");
        w.file("ok/../../escaped2.txt", "x");
        w.file("/absolute.txt", "a");  // the "/" is dropped, as tar does
        w.link("link", enc(outside).constData());
        w.file("link/through-the-link.txt", "x");
        w.hardlink("hard", "../../outside/target");
        w.file("fine.txt", "f");
    }
    const Done x = extract({evil});
    CHECK_EQ(fx::names(outside), QStringList());       // nothing landed outside
    CHECK(!fx::exists(t.path() + "/escaped.txt"));
    CHECK(!fx::exists(t.path() + "/escaped2.txt"));
    CHECK_EQ(x.r.created, QStringList{d + "/evil"});
    CHECK_EQ(fx::get(d + "/evil/absolute.txt"), QByteArray("a"));
    CHECK_EQ(fx::get(d + "/evil/fine.txt"), QByteArray("f"));
    CHECK(QFileInfo(d + "/evil/link").isSymLink());    // the link itself is fine to create
    CHECK_EQ(x.errors.size(), 4);                      // the four that were refused, each named
}

TEST(archive_extract_drops_setuid_and_skips_devices) {
    Scratch t;
    {
        Writer w(t.path() + "/s.tar.gz", tarGz);
        w.file("tool", "#!/bin/sh\n", 04755);
        struct archive_entry *e = archive_entry_new();
        archive_entry_set_pathname(e, "fifo");
        archive_entry_set_filetype(e, AE_IFIFO);
        archive_entry_set_perm(e, 0644);
        archive_write_header(w.a, e);
        archive_entry_free(e);
    }
    const Done x = extract({t.path() + "/s.tar.gz"});
    CHECK_EQ(x.errors.size(), 1);  // the fifo
    struct stat st;
    CHECK_EQ(::stat(enc(t.path() + "/tool").constData(), &st), 0);
    CHECK_EQ(unsigned(st.st_mode & 07777), 0755u);
}

TEST(archive_single_compressed_file_and_7z) {
    Scratch t;
    {
        Writer w(t.path() + "/notes.txt.gz", [](struct archive *a) {
            archive_write_set_format_raw(a);
            archive_write_add_filter_gzip(a);
        });
        w.file("data", "hello");
    }
    CHECK_EQ(extract({t.path() + "/notes.txt.gz"}).r.created, QStringList{t.path() + "/notes.txt"});
    CHECK_EQ(fx::get(t.path() + "/notes.txt"), QByteArray("hello"));

    {
        Writer w(t.path() + "/pack.7z", [](struct archive *a) { archive_write_set_format_7zip(a); });
        w.dir("pack/");
        w.file("pack/a.bin", fx::pattern(200000));
    }
    QDir().mkpath(t.path() + "/out");
    const Done x = extract({t.path() + "/pack.7z"}, t.path() + "/out");
    CHECK_EQ(x.errors, QStringList());
    CHECK_EQ(fx::get(t.path() + "/out/pack/a.bin"), fx::pattern(200000));
}

TEST(archive_damaged_archive_reports_and_leaves_nothing) {
    Scratch t;
    fx::put(t.path() + "/junk.zip", "PK\x03\x04 this is not a zip at all");
    QDir().mkpath(t.path() + "/out");
    const Done x = extract({t.path() + "/junk.zip"}, t.path() + "/out");
    CHECK_EQ(x.errors.size(), 1);
    CHECK_EQ(fx::names(t.path() + "/out"), QStringList());
}

TEST(archive_cancel_leaves_nothing_behind) {
    Scratch t;
    // Incompressible data, so the archive is big enough to cancel inside.
    QByteArray noise(6 * 1024 * 1024, '\0');
    quint32 x = 12345;
    for (char &c : noise) {
        x = x * 1664525u + 1013904223u;
        c = char(x >> 24);
    }
    fx::put(t.path() + "/src/big/a.bin", noise);
    fx::put(t.path() + "/src/big/b.bin", noise);
    QDir().mkpath(t.path() + "/arc");

    {
        FileJob job(OpKind::Compress, {t.path() + "/src/big"}, t.path() + "/arc");
        job.setChunkSize(64 * 1024);
        job.setProgressInterval(0);
        QObject::connect(&job, &FileJob::progress, [&](const JobProgress &p) {
            if (p.phase == JobProgress::Working && p.bytesDone > 1024 * 1024) job.cancel();
        });
        job.run();
        CHECK(job.result().cancelled);
        CHECK_EQ(fx::names(t.path() + "/arc"), QStringList());
    }

    CHECK_EQ(compress({t.path() + "/src/big"}, t.path() + "/arc", ArchiveFormat::TarGz).errors,
             QStringList());
    QDir().mkpath(t.path() + "/out");
    {
        FileJob job(OpKind::Extract, {t.path() + "/arc/big.tar.gz"}, t.path() + "/out");
        job.setProgressInterval(0);
        QObject::connect(&job, &FileJob::progress, [&](const JobProgress &p) {
            if (p.phase == JobProgress::Working && p.bytesDone > 1024 * 1024) job.cancel();
        });
        job.run();
        CHECK(job.result().cancelled);
        CHECK_EQ(fx::names(t.path() + "/out"), QStringList());
    }
}
#endif  // !Q_OS_WIN
