// core/tests/test_deepcopy.cpp
//
// Round-trip tests for whole trees. Each one builds a tree that is hostile in
// some specific way, runs a job over it, and then compares a full snapshot of
// the source (taken before the job) with the result: type, size, SHA-256 of
// the content, mode bits, modification time (files AND folders) and the link
// text of every symlink. One mismatch anywhere fails the case and names the
// path.
//
// POSIX only. Windows copies through CopyFileEx and its metadata rules differ;
// these cases are about the read/write loop and the tree walk.
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QMap>
#include <QTemporaryDir>
#include <QThread>

#ifndef Q_OS_WIN

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <atomic>
#include <climits>
#include <cstdio>
#include <thread>

#ifdef Q_OS_MACOS
#include <sys/xattr.h>
#endif

#include "anyfile/fileop.h"
#include "fixtures.h"
#include "harness.h"
#include "treefixtures.h"

using namespace anyfile;

using namespace tf;

namespace {

JobResult run(OpKind kind, const QStringList &src, const QString &dst,
              std::optional<ConflictChoice> answer = std::nullopt) {
    FileJob job(kind, src, dst);
    job.setChunkSize(4096);
    if (answer) job.setDefaultConflictChoice(*answer);
    job.run();
    return job.result();
}

QStringList errorLines(const JobResult &r) {
    QStringList out;
    for (const JobError &e : r.errors) out << e.path + ": " + e.message;
    return out;
}

bool partialsUnder(const QString &root) {
    Snapshot s = snap(root);
    for (auto it = s.cbegin(); it != s.cend(); ++it)
        if (it.key().endsWith(".anyfile-part") || it.key().contains("anyfile-part"))
            return true;
    return false;
}

dev_t deviceOf(const QString &p) {
    struct stat st;
    return ::stat(enc(p).constData(), &st) == 0 ? st.st_dev : dev_t(0);
}

}  // namespace

TEST(deep_copy_round_trip_is_identical) {
    Scratch t;
    const QString src = t.path() + "/src/tree";
    buildTree(src, 150);
    QDir().mkpath(t.path() + "/dst");
    const Snapshot before = snap(src);

    const JobResult r = run(OpKind::Copy, {src}, t.path() + "/dst");
    CHECK_EQ(errorLines(r), QStringList());
    CHECK_EQ(diff(before, snap(t.path() + "/dst/tree")), QStringList());
    CHECK_EQ(diff(before, snap(src)), QStringList());  // the source is untouched
    CHECK(!partialsUnder(t.path() + "/dst"));
}

TEST(deep_tree_on_a_small_stack) {
    // macOS gives a secondary thread 512 KB of stack, and the job runs on one.
    // 256 KB here, and a chain about as deep as this platform's PATH_MAX
    // allows: 1500 levels on Linux, about 400 on macOS.
    Scratch t;
    const QString src = t.path() + "/src/tree";
    const int room = int(PATH_MAX) - int(enc(t.path()).size()) - 64;
    const int depth = qMin(1500, room / 2 - 10);
    QString d = src;
    for (int i = 0; i < depth; ++i) d += "/d";
    fx::put(d + "/leaf.txt", "bottom");
    QDir().mkpath(t.path() + "/dst");

    FileJob job(OpKind::Copy, {src}, t.path() + "/dst");
    QThread *th = QThread::create([&] { job.run(); });
    th->setStackSize(256 * 1024);
    th->start();
    th->wait();
    delete th;
    CHECK_EQ(errorLines(job.result()), QStringList());
    CHECK_EQ(fx::get(QString(d).replace(src, t.path() + "/dst/tree") + "/leaf.txt"),
             QByteArray("bottom"));
}

TEST(fifo_in_tree_is_reported_not_waited_on) {
    Scratch t;
    const QString src = t.path() + "/src/tree";
    fx::put(src + "/before.txt", "b");
    fx::put(src + "/zafter.txt", "z");
    const QString fifo = src + "/pipe";
    CHECK_EQ(::mkfifo(enc(fifo).constData(), 0644), 0);
    QDir().mkpath(t.path() + "/dst");

    FileJob job(OpKind::Copy, {src}, t.path() + "/dst");
    std::atomic<bool> done{false};
    std::thread worker([&] {
        job.run();
        done = true;
    });
    QElapsedTimer w;
    w.start();
    while (!done && w.elapsed() < 5000) QThread::msleep(20);
    const bool finished = done.load();
    CHECK(finished);
    if (!finished) {
        // Unblock the reader stuck in open() so the test can end.
        const int fd = ::open(enc(fifo).constData(), O_WRONLY | O_NONBLOCK);
        if (fd >= 0) ::close(fd);
    }
    worker.join();
    CHECK_EQ(int(job.result().errors.size()), 1);
    CHECK_EQ(fx::get(t.path() + "/dst/tree/zafter.txt"), QByteArray("z"));
    CHECK(!fx::exists(t.path() + "/dst/tree/pipe"));
}

TEST(longest_legal_file_name_copies) {
    // 255 bytes is NAME_MAX on ext4 and APFS. The temporary name must not be
    // longer than the file's own.
    Scratch t;
    const QString name = QString(255 - 4, QLatin1Char('x')) + ".txt";
    const QString src = t.path() + "/src/tree";
    CHECK(fx::put(src + "/" + name, "long"));
    QDir().mkpath(t.path() + "/dst");
    const JobResult r = run(OpKind::Copy, {src}, t.path() + "/dst");
    CHECK_EQ(errorLines(r), QStringList());
    CHECK_EQ(fx::get(t.path() + "/dst/tree/" + name), QByteArray("long"));
    CHECK(!partialsUnder(t.path() + "/dst"));
}

TEST(delete_tree_with_read_only_folders) {
    // Go's module cache is a tree of 0555 folders, and so is a copy of one.
    Scratch t;
    const QString s = t.path() + "/modcache";
    fx::put(s + "/pkg@v1/a.go", "a");
    fx::put(s + "/pkg@v1/sub/b.go", "b");
    chmodPath(s + "/pkg@v1/sub/b.go", 0444);
    chmodPath(s + "/pkg@v1/sub", 0555);
    chmodPath(s + "/pkg@v1", 0555);
    const JobResult r = run(OpKind::Delete, {s}, QString());
    CHECK_EQ(errorLines(r), QStringList());
    CHECK(!fx::exists(s));
}

TEST(cancel_mid_tree_then_replace_all_is_identical) {
    Scratch t;
    const QString src = t.path() + "/src/tree";
    buildTree(src, 40);
    QDir().mkpath(t.path() + "/dst");
    const Snapshot before = snap(src);

    FileJob job(OpKind::Copy, {src}, t.path() + "/dst");
    job.setChunkSize(4096);
    int files = 0;
    QObject::connect(&job, &FileJob::progress, [&](const JobProgress &p) {
        if (p.phase == JobProgress::Working && ++files == 300) job.cancel();
    });
    job.setProgressInterval(0);
    job.run();
    CHECK(job.result().cancelled);
    CHECK(!partialsUnder(t.path() + "/dst"));

    // Folders the cancelled run created already exist on the retry, so they
    // are merged into and keep the times and modes they have; everything else
    // -- every file, link and folder created by the retry -- must match.
    const Snapshot partial = snap(t.path() + "/dst/tree");
    const JobResult r = run(OpKind::Copy, {src}, t.path() + "/dst", ConflictChoice::Replace);
    CHECK_EQ(errorLines(r), QStringList());
    Snapshot want = before;
    for (auto it = partial.cbegin(); it != partial.cend(); ++it)
        if (it.value().type == 'd') want[it.key()] = it.value();
    Snapshot got = snap(t.path() + "/dst/tree");
    for (auto it = partial.cbegin(); it != partial.cend(); ++it)
        if (it.value().type == 'd') got[it.key()].mtime = it.value().mtime;
    CHECK_EQ(diff(want, got), QStringList());
    CHECK(partial.size() < before.size());  // the cancel really was mid-tree
}

TEST(merge_with_skip_keeps_what_was_there) {
    Scratch t;
    const QString src = t.path() + "/src/tree";
    buildTree(src, 10);
    fx::put(t.path() + "/dst/tree/size_1.bin", "OLD");
    fx::put(t.path() + "/dst/tree/wide/f0007.txt", "OLD");
    const Snapshot before = snap(src);

    const JobResult r = run(OpKind::Copy, {src}, t.path() + "/dst", ConflictChoice::Skip);
    CHECK_EQ(errorLines(r), QStringList());
    CHECK_EQ(fx::get(t.path() + "/dst/tree/size_1.bin"), QByteArray("OLD"));
    CHECK_EQ(fx::get(t.path() + "/dst/tree/wide/f0007.txt"), QByteArray("OLD"));
    // Everything else arrived intact. The two skipped files and the two
    // folders that already existed (whose times are not touched) differ.
    QStringList d = diff(before, snap(t.path() + "/dst/tree"));
    d.removeIf([](const QString &l) {
        return l.startsWith("size_1.bin:") || l.startsWith("wide/f0007.txt:") ||
               l.startsWith("<top>:") || l.startsWith("wide:");
    });
    CHECK_EQ(d, QStringList());
}

TEST(move_across_volumes_is_identical_and_removes_the_source) {
    // Only where the machine has a second filesystem to move to; /dev/shm is
    // tmpfs on most Linux systems. Elsewhere this case checks nothing.
    const QString other = QStringLiteral("/dev/shm");
    Scratch t;
    if (!QFileInfo(other).isWritable() || deviceOf(other) == deviceOf(t.path())) {
        std::fprintf(stderr, "  (no second filesystem; cross-volume move not exercised)\n");
        return;
    }
    QTemporaryDir far(other + "/anyfile-test-XXXXXX");
    const QString src = t.path() + "/src/tree";
    buildTree(src, 60);
    const Snapshot before = snap(src);

    const JobResult r = run(OpKind::Move, {src}, far.path());
    CHECK_EQ(errorLines(r), QStringList());
    CHECK_EQ(diff(before, snap(far.path() + "/tree")), QStringList());
    CHECK(!fx::exists(src));
    unlock(far.path());
}

#ifdef Q_OS_MACOS
TEST(xattrs_survive_on_a_read_only_file) {
    // Finder tags and com.apple.quarantine are xattrs. A read-only source is
    // the case that goes wrong if they are written after the mode is.
    Scratch t;
    const QString src = t.path() + "/src/ro.txt";
    fx::put(src, "x");
    const char *name = "com.anyfile.test";
    CHECK_EQ(::setxattr(enc(src).constData(), name, "tag", 3, 0, 0), 0);
    chmodPath(src, 0444);
    QDir().mkpath(t.path() + "/dst");
    const JobResult r = run(OpKind::Copy, {src}, t.path() + "/dst");
    CHECK_EQ(errorLines(r), QStringList());
    char buf[16] = {};
    const ssize_t n =
        ::getxattr(enc(t.path() + "/dst/ro.txt").constData(), name, buf, sizeof buf, 0, 0);
    CHECK_EQ(QByteArray(buf, n < 0 ? 0 : int(n)), QByteArray("tag"));
}
#endif

#endif  // !Q_OS_WIN
