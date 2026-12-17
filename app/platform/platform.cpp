// app/platform/platform.cpp
//
// NOT VERIFIED ON WINDOWS OR macOS. The Linux branch is exercised in the
// sandbox; the other two are written against documented behaviour of
// explorer.exe, wt.exe and open(1). Each says so in the UI by failing visibly
// (the caller reports a false return) rather than silently.
#include "app/platform/platform.h"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QUrl>

#ifndef Q_OS_WIN
#include <unistd.h>  // access()
#endif

namespace anyfile::platform {

QString fileManagerName() {
#if defined(Q_OS_WIN)
    return QStringLiteral("Explorer");
#elif defined(Q_OS_MACOS)
    return QStringLiteral("Finder");
#else
    return QStringLiteral("Files");
#endif
}

bool revealInFileManager(const QString &path) {
#if defined(Q_OS_WIN)
    // explorer.exe parses its own command line, and wants /select,"<path>"
    // as one token with the quotes inside it. QProcess's argument quoting
    // would wrap the whole thing in quotes instead, which Explorer ignores
    // and opens Documents. setNativeArguments passes it through untouched.
    QProcess p;
    p.setProgram(QStringLiteral("explorer.exe"));
    p.setNativeArguments(QStringLiteral("/select,\"%1\"").arg(QDir::toNativeSeparators(path)));
    return p.startDetached();
#elif defined(Q_OS_MACOS)
    return QProcess::startDetached(QStringLiteral("/usr/bin/open"), {QStringLiteral("-R"), path});
#else
    // org.freedesktop.FileManager1.ShowItems selects the item in Nautilus,
    // Dolphin, Nemo, Thunar and Caja. Without a session bus or dbus-send,
    // open the containing folder instead.
    const QString dbus = QStandardPaths::findExecutable(QStringLiteral("dbus-send"));
    if (!dbus.isEmpty()) {
        const QString url = QString::fromUtf8(QUrl::fromLocalFile(path).toEncoded());
        if (QProcess::startDetached(
                dbus, {QStringLiteral("--session"),
                       QStringLiteral("--dest=org.freedesktop.FileManager1"),
                       QStringLiteral("--type=method_call"),
                       QStringLiteral("/org/freedesktop/FileManager1"),
                       QStringLiteral("org.freedesktop.FileManager1.ShowItems"),
                       QStringLiteral("array:string:%1").arg(url), QStringLiteral("string:")}))
            return true;
    }
    return QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
#endif
}

#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
namespace {

// Each terminal and the flag after which it takes a command to run.
struct Term {
    const char *name;
    QStringList flag;
};
const QList<Term> &terminals() {
    static const QList<Term> t = {
        {"x-terminal-emulator", {QStringLiteral("-e")}},
        {"gnome-terminal", {QStringLiteral("--")}},
        {"konsole", {QStringLiteral("-e")}},
        {"xfce4-terminal", {QStringLiteral("-x")}},
        {"mate-terminal", {QStringLiteral("-x")}},
        {"terminator", {QStringLiteral("-x")}},
        {"tilix", {QStringLiteral("-e")}},
        {"lxterminal", {QStringLiteral("-e")}},
        {"qterminal", {QStringLiteral("-e")}},
        {"kitty", {}},
        {"foot", {}},
        {"alacritty", {QStringLiteral("-e")}},
        {"wezterm", {QStringLiteral("start"), QStringLiteral("--")}},
        {"xterm", {QStringLiteral("-e")}},
    };
    return t;
}

}  // namespace
#endif

QStringList terminalCommand() {
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    return {};
#else
    // $TERMINAL takes the flag of the terminal it names, "-e" if unknown --
    // the one nearly every terminal accepts.
    const QString env = qEnvironmentVariable("TERMINAL");
    if (!env.isEmpty()) {
        const QString exe = QStandardPaths::findExecutable(env);
        if (!exe.isEmpty()) {
            const QString base = QFileInfo(exe).fileName();
            for (const Term &t : terminals())
                if (base == QLatin1String(t.name)) return QStringList{exe} + t.flag;
            return {exe, QStringLiteral("-e")};
        }
    }
    for (const Term &t : terminals()) {
        const QString exe = QStandardPaths::findExecutable(QString::fromLatin1(t.name));
        if (!exe.isEmpty()) return QStringList{exe} + t.flag;
    }
    return {};
#endif
}

Executable executableKind(const QString &path) {
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    Q_UNUSED(path);
    return Executable::No;
#else
    const QFileInfo fi(path);  // a link to a program is the program
    if (!fi.isFile()) return Executable::No;
    if (::access(QFile::encodeName(fi.absoluteFilePath()).constData(), X_OK) != 0)
        return Executable::No;
    QFile f(fi.absoluteFilePath());
    if (!f.open(QIODevice::ReadOnly)) return Executable::No;
    const QByteArray head = f.read(4);
    if (head == QByteArray("\x7f" "ELF", 4)) return Executable::Binary;
    if (head.startsWith("#!")) return Executable::Script;
    // Executable text with no "#!" is usually a file that lost its mode bits
    // on a copy from FAT or a zip; it opens as the text it is.
    return Executable::No;
#endif
}

bool runExecutable(const QString &path, QString *error) {
    const QFileInfo fi(path);
    // Fully detached: no stdin, stdout or stderr shared with AnyFile, which
    // may itself have been started from a terminal -- a program run from here
    // must not read that terminal, or keep its pipes open after AnyFile exits.
    QProcess p;
    p.setProgram(fi.absoluteFilePath());
    p.setWorkingDirectory(fi.absolutePath());
    p.setStandardInputFile(QProcess::nullDevice());
    p.setStandardOutputFile(QProcess::nullDevice());
    p.setStandardErrorFile(QProcess::nullDevice());
    if (p.startDetached()) return true;
    if (error)
        *error = QStringLiteral("\"%1\" could not be started. If it is on a shared or removable "
                                "drive, that drive may not allow running programs.")
                     .arg(fi.fileName());
    return false;
}

bool runInTerminal(const QString &path, QString *error) {
    const QFileInfo fi(path);
#if defined(Q_OS_MACOS)
    if (QProcess::startDetached(QStringLiteral("/usr/bin/open"),
                                {QStringLiteral("-a"), QStringLiteral("Terminal"), fi.absoluteFilePath()}))
        return true;
    if (error) *error = QStringLiteral("Terminal could not be opened.");
    return false;
#elif defined(Q_OS_WIN)
    // A console window that stays open after the program ends.
    const QString native = QDir::toNativeSeparators(fi.absoluteFilePath());
    if (QProcess::startDetached(QStringLiteral("cmd.exe"),
                                {QStringLiteral("/k"), QLatin1Char('"') + native + QLatin1Char('"')},
                                QDir::toNativeSeparators(fi.absolutePath())))
        return true;
    if (error) *error = QStringLiteral("A console window could not be opened.");
    return false;
#else
    const QStringList term = terminalCommand();
    if (term.isEmpty()) {
        if (error)
            *error = QStringLiteral("No terminal emulator was found. Install one (for example: "
                                    "sudo apt install xterm), or set $TERMINAL.");
        return false;
    }
    // In the program's own folder; then the status, and a pause, so the
    // window does not vanish with the output.
    static const QString script = QStringLiteral(
        "cd \"$(dirname \"$1\")\" || exit 1; \"$1\"; s=$?; "
        "printf '\\n[%s exited with status %d] Press Enter to close.' \"$(basename \"$1\")\" \"$s\"; "
        "read _");
    const QStringList cmd = term + QStringList{QStringLiteral("/bin/sh"), QStringLiteral("-c"), script,
                                               QStringLiteral("sh"), fi.absoluteFilePath()};
    if (QProcess::startDetached(cmd.first(), cmd.mid(1), fi.absolutePath())) return true;
    if (error) *error = QStringLiteral("%1 could not be started.").arg(QFileInfo(term.first()).fileName());
    return false;
#endif
}

bool openTerminalAt(const QString &dir) {
#if defined(Q_OS_WIN)
    const QString native = QDir::toNativeSeparators(dir);
    // Windows Terminal when it is installed (wt.exe is an app execution
    // alias), the console host otherwise.
    if (QProcess::startDetached(QStringLiteral("wt.exe"), {QStringLiteral("-d"), native}))
        return true;
    return QProcess::startDetached(QStringLiteral("cmd.exe"), {}, native);
#elif defined(Q_OS_MACOS)
    return QProcess::startDetached(QStringLiteral("/usr/bin/open"),
                                   {QStringLiteral("-a"), QStringLiteral("Terminal"), dir});
#else
    // The terminal on its own, without a command: every one of these starts
    // in its working directory, which startDetached sets.
    const QStringList term = terminalCommand();
    return !term.isEmpty() && QProcess::startDetached(term.first(), {}, dir);
#endif
}

}  // namespace anyfile::platform
