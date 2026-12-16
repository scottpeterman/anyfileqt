// app/platform/openwith.h
//
// Open with: which applications can open a file, opening files with one of
// them, and making one the default. Each platform answers from its own
// registry, so the list is the one Finder, Explorer or the desktop shows:
//
//   macOS    Launch Services through NSWorkspace (openwith_mac.mm)
//   Windows  the shell's association handlers, SHAssocEnumHandlers, and its
//            own Open With dialog (openwith_win.cpp)
//   Linux    the freedesktop .desktop and mimeapps.list specs (xdgapps.h,
//            openwith_linux.cpp)
//
// Double-click is not routed through here: QDesktopServices already opens a
// file with its default application on all three.
#pragma once

#include <QIcon>
#include <QList>
#include <QString>
#include <QStringList>

class QWidget;

namespace anyfile::platform {

struct AppInfo {
    // What the platform needs to launch it again: the .app bundle path on
    // macOS, the handler's executable path on Windows, the desktop file id on
    // Linux.
    QString id;
    QString name;
    bool isDefault = false;
};

// The applications for the first of paths, the default first and the rest
// by name. Empty when nothing is registered, or for a folder.
QList<AppInfo> appsForFiles(const QStringList &paths);

QIcon appIcon(const AppInfo &app);

// Opens every path with app. false, with a reason, only when it could not even
// be started; a launch that fails later is reported by the application itself.
bool openWith(const QStringList &paths, const AppInfo &app, QString *error = nullptr);

// Whether setDefaultApp() can work here. false on Windows, where only the
// system's own dialog may change a default, and on macOS before 12.
bool canSetDefault();
bool setDefaultApp(const QString &file, const AppInfo &app, QString *error = nullptr);

// "Choose another app" where the system has its own chooser that sets the
// default too (Windows). true when it was shown; false means use AnyFile's.
bool showNativeChooser(QWidget *parent, const QString &file);

// An application picked by hand ("Browse..."): a .app bundle on macOS, an
// executable elsewhere. Its isDefault is false; on Linux its id is an
// absolute path, which openWith() runs directly and setDefaultApp() refuses.
AppInfo appFromPath(const QString &path);

}  // namespace anyfile::platform
