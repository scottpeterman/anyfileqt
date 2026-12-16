// core/tests/treefixtures.h
//
// Whole-tree snapshots for round-trip tests: every entry's type, mode, size,
// SHA-256, mtime and link text, compared path by path. And the hostile tree
// that test_deepcopy.cpp and test_archive.cpp both push through.
//
// POSIX only.
#pragma once

#ifndef Q_OS_WIN

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QMap>
#include <QTemporaryDir>

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include <climits>

#include "fixtures.h"

namespace tf {

inline QByteArray enc(const QString &p) { return QFile::encodeName(p); }

struct Node {
    char type = '?';  // f d l s(pecial)
    unsigned mode = 0;
    qint64 size = 0;
    qint64 mtime = 0;
    QByteArray sha;
    QByteArray link;
    bool operator==(const Node &o) const {
        return type == o.type && mode == o.mode && size == o.size && mtime == o.mtime &&
               sha == o.sha && link == o.link;
    }
};

using Snapshot = QMap<QString, Node>;

inline QByteArray sha256(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return QByteArray("<unreadable>");
    QCryptographicHash h(QCryptographicHash::Sha256);
    h.addData(&f);
    return h.result().toHex();
}

inline void walk(const QString &abs, const QString &rel, Snapshot &out) {
    struct stat st;
    if (::lstat(enc(abs).constData(), &st) != 0) {
        out.insert(rel, Node{});
        return;
    }
    Node n;
    n.mtime = qint64(st.st_mtime);
    if (S_ISLNK(st.st_mode)) {
        n.type = 'l';
        QByteArray buf(PATH_MAX, '\0');
        const ssize_t k = ::readlink(enc(abs).constData(), buf.data(), size_t(buf.size()));
        buf.truncate(k < 0 ? 0 : qsizetype(k));
        n.link = buf;
        n.mtime = 0;  // a link's own time is not something any copier keeps
    } else if (S_ISDIR(st.st_mode)) {
        n.type = 'd';
        n.mode = st.st_mode & 07777;
        // A folder's own time is only checked if it can be listed; listing is
        // done before anything here could change it.
        const QStringList kids = QDir(abs).entryList(
            QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDir::Name);
        for (const QString &k : kids)
            walk(abs + '/' + k, rel.isEmpty() ? k : rel + '/' + k, out);
    } else if (S_ISREG(st.st_mode)) {
        n.type = 'f';
        n.mode = st.st_mode & 07777;
        n.size = qint64(st.st_size);
        n.sha = sha256(abs);
    } else {
        n.type = 's';
    }
    out.insert(rel, n);
}

inline Snapshot snap(const QString &root) {
    Snapshot s;
    walk(root, QString(), s);
    return s;
}

// Every difference, one line each, capped so a total failure stays readable.
inline QStringList diff(const Snapshot &want, const Snapshot &got) {
    QStringList out;
    const auto add = [&](const QString &s) {
        if (out.size() < 25) out << s;
    };
    for (auto it = want.cbegin(); it != want.cend(); ++it) {
        const QString key = it.key().isEmpty() ? QStringLiteral("<top>") : it.key();
        if (!got.contains(it.key())) {
            add("missing: " + key);
            continue;
        }
        const Node &a = it.value();
        const Node &b = got.value(it.key());
        if (a == b) continue;
        QStringList why;
        if (a.type != b.type) why << QStringLiteral("type %1->%2").arg(a.type).arg(b.type);
        if (a.mode != b.mode)
            why << QStringLiteral("mode %1->%2").arg(a.mode, 0, 8).arg(b.mode, 0, 8);
        if (a.size != b.size) why << QStringLiteral("size %1->%2").arg(a.size).arg(b.size);
        if (a.mtime != b.mtime) why << QStringLiteral("mtime %1->%2").arg(a.mtime).arg(b.mtime);
        if (a.sha != b.sha) why << QStringLiteral("content");
        if (a.link != b.link)
            why << QStringLiteral("link %1->%2").arg(QString::fromUtf8(a.link),
                                                     QString::fromUtf8(b.link));
        add(key + ": " + why.join(", "));
    }
    for (auto it = got.cbegin(); it != got.cend(); ++it)
        if (!want.contains(it.key())) add("extra: " + it.key());
    return out;
}

inline void setTimes(const QString &p, qint64 secs) {
    const struct timespec ts[2] = {{time_t(secs), 0}, {time_t(secs), 0}};
    ::utimensat(AT_FDCWD, enc(p).constData(), ts, AT_SYMLINK_NOFOLLOW);
}

inline void chmodPath(const QString &p, unsigned mode) { ::chmod(enc(p).constData(), mode_t(mode)); }

// Makes everything under root owner-writable again, so QTemporaryDir can
// remove a tree that has read-only folders in it.
inline void unlock(const QString &root) {
    struct stat st;
    if (::lstat(enc(root).constData(), &st) != 0 || !S_ISDIR(st.st_mode)) return;
    ::chmod(enc(root).constData(), st.st_mode | S_IRWXU);
    for (const QString &k : QDir(root).entryList(QDir::AllEntries | QDir::NoDotAndDotDot |
                                                 QDir::Hidden | QDir::System))
        unlock(root + '/' + k);
}

struct Scratch {
    QTemporaryDir dir;
    QString path() const { return dir.path(); }
    ~Scratch() { unlock(dir.path()); }
};

// The hostile tree. depth is the length of the deep/d/d/d... chain.
inline void buildTree(const QString &root, int depth) {
    QDir().mkpath(root);
    // Sizes either side of the 4 KB chunk the jobs below use.
    const qint64 sizes[] = {0, 1, 4095, 4096, 4097, 300 * 1024 + 7};
    for (qint64 s : sizes) fx::put(root + QStringLiteral("/size_%1.bin").arg(s), fx::pattern(s));

    for (int i = 0; i < 1500; ++i)
        fx::put(root + QStringLiteral("/wide/f%1.txt").arg(i, 4, 10, QLatin1Char('0')),
                QByteArray::number(i));

    fx::put(root + QStringLiteral("/Ünïcødé 日本語.txt"), "u");
    fx::put(root + QStringLiteral("/with  two spaces.txt"), "s");
    fx::put(root + QStringLiteral("/.hidden"), "h");
    fx::put(root + QStringLiteral("/line\nbreak.txt"), "n");
    fx::put(root + QStringLiteral("/quote'\"and*glob?.txt"), "q");
    QDir().mkpath(root + "/empty");
    QDir().mkpath(root + "/.hidden_dir/inner");

    // Links: relative to a file, relative to a folder, absolute, dangling, and
    // one that points at itself.
    QFile::link("size_1.bin", root + "/link_file");
    ::symlink("wide", enc(root + "/link_dir").constData());
    ::symlink("/", enc(root + "/link_abs").constData());
    ::symlink("does/not/exist", enc(root + "/link_dangling").constData());
    ::symlink("link_loop", enc(root + "/link_loop").constData());

    fx::put(root + "/modes/readonly.txt", "r");
    fx::put(root + "/modes/exec.sh", "#!/bin/sh\n");
    fx::put(root + "/modes/private.txt", "p");
    fx::put(root + "/modes/ro_dir/inside.txt", "i");
    fx::put(root + "/modes/private_dir/inside.txt", "i");
    chmodPath(root + "/modes/readonly.txt", 0444);
    chmodPath(root + "/modes/exec.sh", 0755);
    chmodPath(root + "/modes/private.txt", 0600);

    QString d = root + "/deep";
    for (int i = 0; i < depth; ++i) {
        d += "/d";
        fx::put(d + "/f", QByteArray::number(i));
    }

    // Times last, deepest first, so creating a child never moves a parent's
    // time after it was set. Every item gets a different time.
    Snapshot s = snap(root);
    qint64 t = 1500000000;
    for (auto it = s.cend(); it != s.cbegin();) {
        --it;
        if (it.value().type == 'l') continue;
        setTimes(it.key().isEmpty() ? root : root + '/' + it.key(), t);
        t += 61;
    }
    // Folder modes after their contents and times: a 0555 folder cannot take
    // new entries, and chmod does not move mtime.
    chmodPath(root + "/modes/private_dir", 0700);
    chmodPath(root + "/modes/ro_dir", 0555);
}

inline Snapshot sub(const Snapshot &s, const QString &prefix) {
    Snapshot out;
    for (auto it = s.cbegin(); it != s.cend(); ++it) {
        if (it.key() == prefix)
            out.insert(QString(), it.value());
        else if (it.key().startsWith(prefix + '/'))
            out.insert(it.key().mid(prefix.size() + 1), it.value());
    }
    return out;
}


}  // namespace tf

#endif  // !Q_OS_WIN
