// app/platform/openwith_linux.cpp -- Open with on freedesktop systems.
#include "app/platform/openwith.h"

#include <QDir>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QLocale>
#include <QMimeDatabase>
#include <QProcess>
#include <QStandardPaths>

#include <memory>

#include "app/platform/xdgapps.h"

namespace anyfile::platform {

namespace {

// Rebuilt when the XDG variables change, which only the tests do.
xdg::Database &db() {
    static std::unique_ptr<xdg::Database> d;
    static QString key;
    const xdg::Dirs dirs = xdg::Dirs::fromEnvironment();
    const QString k = dirs.configHome + dirs.configDirs.join(':') + dirs.dataHome +
                      dirs.dataDirs.join(':') + dirs.desktops.join(':');
    if (!d || k != key) {
        d = std::make_unique<xdg::Database>(dirs, QLocale::system().name());
        key = k;
    }
    return *d;
}

// The file's type, its aliases, then its parents. octet-stream is every
// binary file's parent and would offer a hex editor for everything; it is
// only used when it is the type itself.
QStringList typesOf(const QString &path) {
    const QMimeType t = QMimeDatabase().mimeTypeForFile(path);
    QStringList out{t.name()};
    out << t.aliases();
    for (const QString &p : t.allAncestors())
        if (p != QLatin1String("application/octet-stream")) out << p;
    return out;
}

// Terminal=true applications (vim, htop) need a terminal to run in. Each of
// these takes the command after the flag shown.
QStringList terminalPrefix() {
    const QList<QPair<QString, QStringList>> terms = {
        {qEnvironmentVariable("TERMINAL"), {QStringLiteral("-e")}},
        {QStringLiteral("x-terminal-emulator"), {QStringLiteral("-e")}},
        {QStringLiteral("gnome-terminal"), {QStringLiteral("--")}},
        {QStringLiteral("konsole"), {QStringLiteral("-e")}},
        {QStringLiteral("xfce4-terminal"), {QStringLiteral("-x")}},
        {QStringLiteral("kitty"), {}},
        {QStringLiteral("alacritty"), {QStringLiteral("-e")}},
        {QStringLiteral("xterm"), {QStringLiteral("-e")}},
    };
    for (const auto &t : terms) {
        if (t.first.isEmpty()) continue;
        const QString exe = QStandardPaths::findExecutable(t.first);
        if (!exe.isEmpty()) return QStringList{exe} + t.second;
    }
    return {};
}

}  // namespace

QList<AppInfo> appsForFiles(const QStringList &paths) {
    QList<AppInfo> out;
    if (paths.isEmpty() || QFileInfo(paths.first()).isDir()) return out;
    const QStringList types = typesOf(paths.first());
    const std::optional<xdg::DesktopEntry> def = db().defaultFor(types);
    for (const xdg::DesktopEntry &e : db().appsFor(types))
        out << AppInfo{e.id, e.name, def && def->id == e.id};
    // appsFor() puts a named default first; a fallback default may not be
    // first, so move it.
    for (int i = 1; i < out.size(); ++i)
        if (out[i].isDefault) out.move(i, 0);
    return out;
}

QIcon appIcon(const AppInfo &app) {
    if (QDir::isAbsolutePath(app.id)) return QFileIconProvider().icon(QFileInfo(app.id));
    const std::optional<xdg::DesktopEntry> e = db().entry(app.id);
    if (e && !e->icon.isEmpty()) {
        if (QDir::isAbsolutePath(e->icon)) return QIcon(e->icon);
        const QIcon themed = QIcon::fromTheme(e->icon);
        if (!themed.isNull()) return themed;
    }
    return QIcon::fromTheme(QStringLiteral("application-x-executable"));
}

bool openWith(const QStringList &paths, const AppInfo &app, QString *error) {
    if (paths.isEmpty()) return false;
    if (QDir::isAbsolutePath(app.id)) {  // picked with Browse...
        if (QProcess::startDetached(app.id, paths)) return true;
        if (error) *error = QStringLiteral("%1 could not be started.").arg(app.name);
        return false;
    }
    const std::optional<xdg::DesktopEntry> e = db().entry(app.id);
    if (!e) {
        if (error) *error = QStringLiteral("%1 is no longer installed.").arg(app.name);
        return false;
    }
    const QList<QStringList> runs = xdg::expandExec(*e, paths);
    if (runs.isEmpty()) {
        if (error) *error = QStringLiteral("%1 has an Exec line that cannot be read.").arg(app.name);
        return false;
    }
    const QStringList term = e->terminal ? terminalPrefix() : QStringList();
    if (e->terminal && term.isEmpty()) {
        if (error) *error = QStringLiteral("%1 needs a terminal, and none was found.").arg(app.name);
        return false;
    }
    const QString dir = e->workDir.isEmpty() ? QFileInfo(paths.first()).absolutePath() : e->workDir;
    for (const QStringList &run : runs) {
        const QStringList cmd = term + run;
        if (!QProcess::startDetached(cmd.first(), cmd.mid(1), dir)) {
            if (error) *error = QStringLiteral("%1 could not be started.").arg(app.name);
            return false;
        }
    }
    return true;
}

bool canSetDefault() { return true; }

bool setDefaultApp(const QString &file, const AppInfo &app, QString *error) {
    if (QDir::isAbsolutePath(app.id)) {
        if (error) *error = QStringLiteral("Only an installed application can be the default.");
        return false;
    }
    return db().setDefault(QMimeDatabase().mimeTypeForFile(file).name(), app.id, error);
}

bool showNativeChooser(QWidget *, const QString &) { return false; }

AppInfo appFromPath(const QString &path) {
    return AppInfo{QFileInfo(path).absoluteFilePath(), QFileInfo(path).fileName(), false};
}

}  // namespace anyfile::platform
