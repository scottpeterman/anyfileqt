// app/platform/platform.h
//
// The seam for everything that is one platform's business. The rest of the
// application calls these and does not #ifdef.
//
// What is here today is small and process-launching. What belongs here next,
// each behind a function with a portable fallback:
//
//   Windows   the Explorer shell context menu (IContextMenu over the selection,
//             so 7-Zip, Git, Open with and the cloud-sync verbs appear),
//             IThumbnailCache thumbnails, This PC / Recycle Bin through the
//             shell namespace, drive arrival and removal (WM_DEVICECHANGE)
//   macOS     Quick Look (QLPreviewPanel, an .mm file), Finder tags
//   Linux     freedesktop thumbnails (~/.cache/thumbnails), udisks mount events
#pragma once

#include <QString>
#include <QStringList>

namespace anyfile::platform {

// "Explorer", "Finder", or "Files".
QString fileManagerName();

// Opens the system file manager with path selected.
bool revealInFileManager(const QString &path);

// Opens a terminal whose working directory is dir.
bool openTerminalAt(const QString &dir);

// --- running programs (Linux and the BSDs) -----------------------------------
//
// On Windows and macOS a double-click already runs a program: ShellExecute
// runs an .exe, and Launch Services opens a Unix executable in Terminal. On
// Linux it goes to xdg-open, which looks for an application to open the file
// WITH and never runs it. These close that gap, the way GNOME Files does: a
// compiled program runs, a script asks first.

enum class Executable {
    No,      // not executable by this user, or not a program: open it as a file
    Binary,  // ELF, AppImages included
    Script,  // starts with "#!"
};

// Always No on Windows and macOS, where the system's own open handles it.
Executable executableKind(const QString &path);

// Starts path detached, in its own folder. false, with a reason, when it could
// not be started at all -- a folder on a drive mounted noexec, for one.
bool runExecutable(const QString &path, QString *error = nullptr);

// Runs path in a terminal window, in its own folder, and keeps the window open
// after it exits with its exit status shown, so a command-line tool's output
// can be read.
bool runInTerminal(const QString &path, QString *error = nullptr);

// The terminal emulator to run a command in, as program and arguments with the
// command to be appended ("xterm -e", "gnome-terminal --"). $TERMINAL first,
// then the Debian alternative, then the common ones. Empty when none is
// installed. Linux and the BSDs only.
QStringList terminalCommand();

}  // namespace anyfile::platform
