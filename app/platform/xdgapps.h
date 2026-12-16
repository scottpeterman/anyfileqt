// app/platform/xdgapps.h
//
// Which applications open a file, on Linux and the other freedesktop systems:
// the Desktop Entry spec (.desktop files) and the MIME Applications
// Associations spec (mimeapps.list), implemented here rather than through GIO
// so the project stays Qt and CMake only.
//
// QtCore only, and compiled on every platform: the directories are passed in,
// so the tests run against a scratch tree on macOS and Windows CI too. Only
// openwith_linux.cpp uses it for real.
//
// What is followed, and what is simplified:
//   - Desktop files are looked up by id in $XDG_DATA_HOME then $XDG_DATA_DIRS,
//     first hit wins; "kde/foo.desktop" under applications/ has id
//     "kde-foo.desktop". Hidden=true and a TryExec that is not on PATH make an
//     entry not installed.
//   - mimeapps.list is read from, in order: $XDG_CONFIG_HOME, $XDG_CONFIG_DIRS,
//     $XDG_DATA_HOME/applications, $XDG_DATA_DIRS/applications -- each as
//     <desktop>-mimeapps.list for every $XDG_CURRENT_DESKTOP entry, then
//     mimeapps.list.
//   - The default is the first installed id in any [Default Applications]
//     line for the type, trying the type, its aliases, then its parents.
//   - Removed Associations are collected from every file. The spec scopes a
//     removal to its own file and the ones below it; in practice nothing adds
//     back in a lower file what a higher one removed.
//   - Apps that say NoDisplay=true are offered only when they are the default
//     or were added explicitly, as GNOME and KDE do.
#pragma once

#include <QDateTime>
#include <QHash>
#include <QSet>
#include <QList>
#include <QString>
#include <QStringList>

#include <optional>

namespace anyfile::xdg {

struct Dirs {
    QString configHome;
    QStringList configDirs;
    QString dataHome;
    QStringList dataDirs;
    QStringList desktops;  // $XDG_CURRENT_DESKTOP, lower-cased, ':'-split

    // The spec's defaults where a variable is unset or empty.
    static Dirs fromEnvironment();
};

struct DesktopEntry {
    QString id;      // "org.gnome.TextEditor.desktop"
    QString path;    // the file it was read from
    QString name;    // localized where the file has the locale's Name[...]
    QString icon;    // a theme name or an absolute path
    QString exec;    // after the string unescaping, before argument splitting
    QString workDir; // Path=
    QStringList mimeTypes;
    bool terminal = false;
    bool noDisplay = false;
    bool installed = true;  // false for Hidden=true or a missing TryExec
};

// One [Desktop Entry] group. nullopt for anything that is not an
// Application with an Exec line.
std::optional<DesktopEntry> parseDesktopFile(const QString &path, const QString &id,
                                             const QString &locale);

// The Exec value split into arguments by the spec's quoting rules. nullopt on
// an unterminated quote.
std::optional<QStringList> splitExec(const QString &exec);

// The command lines that open files with entry: one when it takes %F or %U
// (or no file code at all -- the files are then appended, as KDE does), one
// per file when it takes %f or %u. Each is program then arguments.
QList<QStringList> expandExec(const DesktopEntry &entry, const QStringList &files);

class Database {
public:
    explicit Database(Dirs dirs, QString locale = QString());

    // Every installed entry, read once and re-read when a directory changes.
    std::optional<DesktopEntry> entry(const QString &id);

    // The default first (when there is one), then the rest in the spec's
    // order: Added Associations, then every entry that lists the type, by
    // name. mimeTypes is the file's type, then its aliases, then its parents.
    QList<DesktopEntry> appsFor(const QStringList &mimeTypes);
    std::optional<DesktopEntry> defaultFor(const QStringList &mimeTypes);

    // Writes $XDG_CONFIG_HOME/mimeapps.list: the [Default Applications] line
    // for mimeType, and the id at the front of its [Added Associations] line.
    // Everything else in the file is kept as it was.
    bool setDefault(const QString &mimeType, const QString &id, QString *error = nullptr);

    const Dirs &dirs() const { return m_dirs; }

private:
    struct Lists {
        QHash<QString, QStringList> defaults, added;
        QSet<QString> removed;  // "type\nid"
    };
    void refresh();
    Lists readLists() const;
    QStringList listFiles() const;
    QStringList appDirs() const;

    Dirs m_dirs;
    QString m_locale;
    QHash<QString, DesktopEntry> m_entries;   // by id
    QHash<QString, QDateTime> m_dirStamps;    // applications dir -> mtime when read
};

}  // namespace anyfile::xdg
