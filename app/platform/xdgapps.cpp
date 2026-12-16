// app/platform/xdgapps.cpp
#include "app/platform/xdgapps.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <QTextStream>
#include <QUrl>

#include <algorithm>

#include "anyfile/naming.h"

namespace anyfile::xdg {

namespace {

QStringList envList(const char *name, const QStringList &fallback) {
    QStringList out;
    for (const QString &p : qEnvironmentVariable(name).split(QLatin1Char(':'), Qt::SkipEmptyParts))
        if (QDir::isAbsolutePath(p)) out << QDir::cleanPath(p);
    return out.isEmpty() ? fallback : out;
}

QString envDir(const char *name, const QString &fallback) {
    const QString v = qEnvironmentVariable(name);
    return QDir::isAbsolutePath(v) ? QDir::cleanPath(v) : fallback;
}

// The Desktop Entry spec's escapes for string values: \s \n \t \r \\.
QString unescapeValue(const QString &v) {
    QString out;
    out.reserve(v.size());
    for (int i = 0; i < v.size(); ++i) {
        const QChar c = v.at(i);
        if (c != QLatin1Char('\\') || i + 1 == v.size()) {
            out += c;
            continue;
        }
        const QChar n = v.at(++i);
        switch (n.unicode()) {
        case 's': out += QLatin1Char(' '); break;
        case 'n': out += QLatin1Char('\n'); break;
        case 't': out += QLatin1Char('\t'); break;
        case 'r': out += QLatin1Char('\r'); break;
        case '\\': out += QLatin1Char('\\'); break;
        default: out += QLatin1Char('\\'); out += n; break;  // left for splitExec
        }
    }
    return out;
}

QStringList splitList(const QString &v) {
    QStringList out;
    for (const QString &s : v.split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
        const QString t = s.trimmed();
        if (!t.isEmpty()) out << t;
    }
    return out;
}

bool onPath(const QString &program) {
    if (QDir::isAbsolutePath(program)) return QFileInfo(program).isExecutable();
    return !QStandardPaths::findExecutable(program).isEmpty();
}

// Groups of an INI-like file as ordered (group, key, value) lines. Comments
// and blank lines are kept so setDefault() can write the file back intact.
struct IniLine {
    QString group;  // the group this line is in
    QString key;    // empty for a group header, comment or blank
    QString value;
    QString raw;
};

QList<IniLine> readIni(const QString &path) {
    QList<IniLine> out;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return out;
    QTextStream in(&f);
    QString group;
    while (!in.atEnd()) {
        const QString raw = in.readLine();
        const QString line = raw.trimmed();
        IniLine l;
        l.raw = raw;
        if (line.startsWith(QLatin1Char('[')) && line.endsWith(QLatin1Char(']'))) {
            group = line.mid(1, line.size() - 2);
            l.group = group;
            out << l;
            continue;
        }
        l.group = group;
        if (!line.isEmpty() && !line.startsWith(QLatin1Char('#'))) {
            const int eq = line.indexOf(QLatin1Char('='));
            if (eq > 0) {
                l.key = line.left(eq).trimmed();
                l.value = line.mid(eq + 1).trimmed();
            }
        }
        out << l;
    }
    return out;
}

}  // namespace

// --- directories --------------------------------------------------------------

Dirs Dirs::fromEnvironment() {
    const QString home = QDir::homePath();
    Dirs d;
    d.configHome = envDir("XDG_CONFIG_HOME", home + QStringLiteral("/.config"));
    d.configDirs = envList("XDG_CONFIG_DIRS", {QStringLiteral("/etc/xdg")});
    d.dataHome = envDir("XDG_DATA_HOME", home + QStringLiteral("/.local/share"));
    d.dataDirs = envList("XDG_DATA_DIRS",
                         {QStringLiteral("/usr/local/share"), QStringLiteral("/usr/share")});
    for (const QString &s :
         qEnvironmentVariable("XDG_CURRENT_DESKTOP").split(QLatin1Char(':'), Qt::SkipEmptyParts))
        d.desktops << s.toLower();
    return d;
}

// --- desktop files ------------------------------------------------------------

std::optional<DesktopEntry> parseDesktopFile(const QString &path, const QString &id,
                                             const QString &locale) {
    const QList<IniLine> lines = readIni(path);
    QHash<QString, QString> kv;
    for (const IniLine &l : lines)
        if (l.group == QLatin1String("Desktop Entry") && !l.key.isEmpty() && !kv.contains(l.key))
            kv.insert(l.key, l.value);
    if (kv.value(QStringLiteral("Type")) != QLatin1String("Application")) return std::nullopt;
    if (!kv.contains(QStringLiteral("Exec"))) return std::nullopt;

    // Name[sr_RS@latin], then Name[sr_RS], Name[sr@latin], Name[sr], Name --
    // the spec's order, without the modifier forms nobody ships.
    const auto localized = [&](const QString &key) {
        if (!locale.isEmpty()) {
            const QString lang = locale.section(QLatin1Char('_'), 0, 0);
            for (const QString &l : {locale, lang}) {
                const QString v = kv.value(key + QLatin1Char('[') + l + QLatin1Char(']'));
                if (!v.isEmpty()) return unescapeValue(v);
            }
        }
        return unescapeValue(kv.value(key));
    };

    DesktopEntry e;
    e.id = id;
    e.path = path;
    e.name = localized(QStringLiteral("Name"));
    if (e.name.isEmpty()) e.name = QFileInfo(path).completeBaseName();
    e.icon = unescapeValue(kv.value(QStringLiteral("Icon")));
    e.exec = unescapeValue(kv.value(QStringLiteral("Exec")));
    e.workDir = unescapeValue(kv.value(QStringLiteral("Path")));
    e.mimeTypes = splitList(kv.value(QStringLiteral("MimeType")));
    e.terminal = kv.value(QStringLiteral("Terminal")) == QLatin1String("true");
    e.noDisplay = kv.value(QStringLiteral("NoDisplay")) == QLatin1String("true");
    if (kv.value(QStringLiteral("Hidden")) == QLatin1String("true")) e.installed = false;
    const QString tryExec = unescapeValue(kv.value(QStringLiteral("TryExec")));
    if (!tryExec.isEmpty() && !onPath(tryExec)) e.installed = false;
    return e;
}

// --- Exec ---------------------------------------------------------------------

std::optional<QStringList> splitExec(const QString &exec) {
    // Arguments are separated by spaces. A double-quoted argument keeps its
    // spaces, and inside one \" \` \$ \\ stand for the character.
    QStringList out;
    QString cur;
    bool inArg = false, quoted = false;
    for (int i = 0; i < exec.size(); ++i) {
        const QChar c = exec.at(i);
        if (quoted) {
            if (c == QLatin1Char('\\') && i + 1 < exec.size()) {
                const QChar n = exec.at(i + 1);
                if (n == QLatin1Char('"') || n == QLatin1Char('`') || n == QLatin1Char('$') ||
                    n == QLatin1Char('\\')) {
                    cur += n;
                    ++i;
                    continue;
                }
            }
            if (c == QLatin1Char('"')) {
                quoted = false;
                continue;
            }
            cur += c;
            continue;
        }
        if (c == QLatin1Char('"')) {
            quoted = true;
            inArg = true;
            continue;
        }
        if (c == QLatin1Char(' ') || c == QLatin1Char('\t')) {
            if (inArg) out << cur;
            cur.clear();
            inArg = false;
            continue;
        }
        cur += c;
        inArg = true;
    }
    if (quoted) return std::nullopt;
    if (inArg) out << cur;
    return out;
}

QList<QStringList> expandExec(const DesktopEntry &entry, const QStringList &files) {
    const std::optional<QStringList> argv = splitExec(entry.exec);
    if (!argv || argv->isEmpty()) return {};

    QStringList urls;
    for (const QString &f : files)
        urls << QString::fromUtf8(QUrl::fromLocalFile(f).toEncoded());

    // Which file code, if any. %F/%U take every file in one run; %f/%u one
    // file per run.
    enum { None, Single, Multi } mode = None;
    for (const QString &a : *argv) {
        for (int i = 0; i + 1 < a.size(); ++i) {
            if (a.at(i) != QLatin1Char('%')) continue;
            const QChar c = a.at(i + 1);
            if (c == QLatin1Char('F') || c == QLatin1Char('U')) mode = Multi;
            else if ((c == QLatin1Char('f') || c == QLatin1Char('u')) && mode == None) mode = Single;
            ++i;  // skip the code, so %%f is not read as %f
        }
    }

    const auto build = [&](const QStringList &theseFiles, const QStringList &theseUrls) {
        QStringList out;
        for (const QString &a : *argv) {
            // Codes standing alone as an argument that expand to a list.
            if (a == QLatin1String("%F")) { out << theseFiles; continue; }
            if (a == QLatin1String("%U")) { out << theseUrls; continue; }
            if (a == QLatin1String("%i")) {
                if (!entry.icon.isEmpty()) out << QStringLiteral("--icon") << entry.icon;
                continue;
            }
            QString r;
            bool dropped = false;
            for (int i = 0; i < a.size(); ++i) {
                const QChar c = a.at(i);
                if (c != QLatin1Char('%') || i + 1 == a.size()) {
                    r += c;
                    continue;
                }
                const QChar n = a.at(++i);
                switch (n.unicode()) {
                case '%': r += QLatin1Char('%'); break;
                case 'f': r += theseFiles.value(0); break;
                case 'u': r += theseUrls.value(0); break;
                case 'F': r += theseFiles.value(0); break;  // inside a word: first only
                case 'U': r += theseUrls.value(0); break;
                case 'c': r += entry.name; break;
                case 'k': r += entry.path; break;
                default: break;  // %d %D %n %N %v %m and unknown codes: removed
                }
            }
            // An argument that was nothing but a code with no value (%f with
            // no files) disappears rather than becoming an empty argument.
            if (r.isEmpty() && !a.isEmpty()) dropped = true;
            if (!dropped) out << r;
        }
        if (mode == None) out << theseFiles;
        return out;
    };

    QList<QStringList> runs;
    if (mode == Single && files.size() > 1) {
        for (int i = 0; i < files.size(); ++i) runs << build({files.at(i)}, {urls.at(i)});
    } else {
        runs << build(files, urls);
    }
    return runs;
}

// --- the database -------------------------------------------------------------

Database::Database(Dirs dirs, QString locale) : m_dirs(std::move(dirs)), m_locale(std::move(locale)) {}

QStringList Database::appDirs() const {
    QStringList out{m_dirs.dataHome + QStringLiteral("/applications")};
    for (const QString &d : m_dirs.dataDirs) out << d + QStringLiteral("/applications");
    return out;
}

QStringList Database::listFiles() const {
    QStringList bases{m_dirs.configHome};
    bases << m_dirs.configDirs;
    bases << m_dirs.dataHome + QStringLiteral("/applications");
    for (const QString &d : m_dirs.dataDirs) bases << d + QStringLiteral("/applications");
    QStringList out;
    for (const QString &b : bases) {
        for (const QString &desk : m_dirs.desktops)
            out << b + QLatin1Char('/') + desk + QStringLiteral("-mimeapps.list");
        out << b + QStringLiteral("/mimeapps.list");
    }
    return out;
}

void Database::refresh() {
    // Re-read everything when any applications directory, or any directory
    // under one, changed since the last read. Installing or removing an app
    // touches its directory, and a full read is a few hundred small files.
    bool stale = m_dirStamps.isEmpty();
    QHash<QString, QDateTime> now;
    for (const QString &d : appDirs()) {
        if (!QFileInfo(d).isDir()) continue;
        now.insert(d, QFileInfo(d).lastModified());
        QDirIterator sub(d, QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (sub.hasNext()) {
            const QString s = sub.next();
            now.insert(s, QFileInfo(s).lastModified());
        }
    }
    if (!stale && now == m_dirStamps) return;
    m_dirStamps = now;
    m_entries.clear();

    // Data home first, so a user's own copy of an entry hides the system one.
    for (const QString &d : appDirs()) {
        QDirIterator it(d, {QStringLiteral("*.desktop")}, QDir::Files,
                        QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const QString path = it.next();
            QString id = QDir(d).relativeFilePath(path);
            id.replace(QLatin1Char('/'), QLatin1Char('-'));
            if (m_entries.contains(id)) continue;
            if (std::optional<DesktopEntry> e = parseDesktopFile(path, id, m_locale))
                m_entries.insert(id, *e);
            else
                m_entries.insert(id, DesktopEntry{id, path, {}, {}, {}, {}, {}, false, false, false});
        }
    }
}

std::optional<DesktopEntry> Database::entry(const QString &id) {
    refresh();
    const auto it = m_entries.constFind(id);
    if (it == m_entries.cend() || !it->installed || it->exec.isEmpty()) return std::nullopt;
    return *it;
}

Database::Lists Database::readLists() const {
    Lists l;
    for (const QString &file : listFiles()) {
        for (const IniLine &line : readIni(file)) {
            if (line.key.isEmpty()) continue;
            const QStringList ids = splitList(line.value);
            if (line.group == QLatin1String("Default Applications")) {
                l.defaults[line.key] << ids;
            } else if (line.group == QLatin1String("Added Associations")) {
                l.added[line.key] << ids;
            } else if (line.group == QLatin1String("Removed Associations")) {
                for (const QString &id : ids) l.removed.insert(line.key + QLatin1Char('\n') + id);
            }
        }
    }
    return l;
}

std::optional<DesktopEntry> Database::defaultFor(const QStringList &mimeTypes) {
    refresh();
    const Lists l = readLists();
    for (const QString &mt : mimeTypes) {
        for (const QString &id : l.defaults.value(mt)) {
            if (l.removed.contains(mt + QLatin1Char('\n') + id)) continue;
            if (std::optional<DesktopEntry> e = entry(id)) return e;
        }
    }
    // No default named anywhere: the spec falls back to the most preferred
    // application, which is the first one associated by Added Associations
    // or by MimeType=.
    const QList<DesktopEntry> all = appsFor(mimeTypes);
    if (!all.isEmpty()) return all.first();
    return std::nullopt;
}

QList<DesktopEntry> Database::appsFor(const QStringList &mimeTypes) {
    refresh();
    const Lists l = readLists();
    QList<DesktopEntry> out;
    QSet<QString> seen;
    const auto add = [&](const QString &mt, const QString &id, bool explicitly) {
        if (seen.contains(id) || l.removed.contains(mt + QLatin1Char('\n') + id)) return;
        std::optional<DesktopEntry> e = entry(id);
        if (!e || (e->noDisplay && !explicitly)) return;
        seen.insert(id);
        out << *e;
    };

    // The default, found the same way defaultFor() finds it, but without its
    // fallback so it does not recurse.
    for (const QString &mt : mimeTypes) {
        bool found = false;
        for (const QString &id : l.defaults.value(mt)) {
            if (l.removed.contains(mt + QLatin1Char('\n') + id) || !entry(id)) continue;
            add(mt, id, true);
            found = true;
            break;
        }
        if (found) break;
    }

    for (const QString &mt : mimeTypes) {
        for (const QString &id : l.added.value(mt)) add(mt, id, true);
        QList<DesktopEntry> listing;
        for (const DesktopEntry &e : std::as_const(m_entries)) {
            if (!e.installed || seen.contains(e.id)) continue;
            for (const QString &m : e.mimeTypes) {
                // Exact, or a "image/*" wildcard, which the spec does not
                // define but which real files use.
                const bool hit = m == mt || (m.endsWith(QLatin1String("/*")) &&
                                             mt.startsWith(m.left(m.size() - 1)));
                if (hit) {
                    listing << e;
                    break;
                }
            }
        }
        std::sort(listing.begin(), listing.end(), [](const DesktopEntry &a, const DesktopEntry &b) {
            return naturalCompare(a.name, b.name) < 0;
        });
        for (const DesktopEntry &e : listing) add(mt, e.id, false);
    }
    return out;
}

bool Database::setDefault(const QString &mimeType, const QString &id, QString *error) {
    const QString path = m_dirs.configHome + QStringLiteral("/mimeapps.list");
    QList<IniLine> lines = readIni(path);

    // Sets key in group: replaces the first such line, or appends one at the
    // end of the group, or appends the group.
    const auto set = [&lines](const QString &group, const QString &key, const QString &value) {
        int lastInGroup = -1;
        for (int i = 0; i < lines.size(); ++i) {
            if (lines[i].group != group) continue;
            if (lines[i].key == key) {
                lines[i].value = value;
                lines[i].raw = key + QLatin1Char('=') + value;
                return;
            }
            // After the last key, not after trailing blank lines.
            if (!lines[i].key.isEmpty() || lines[i].raw.trimmed().startsWith(QLatin1Char('[')))
                lastInGroup = i;
        }
        IniLine l;
        l.group = group;
        l.key = key;
        l.value = value;
        l.raw = key + QLatin1Char('=') + value;
        if (lastInGroup >= 0) {
            lines.insert(lastInGroup + 1, l);
            return;
        }
        if (!lines.isEmpty() && !lines.last().raw.trimmed().isEmpty()) {
            IniLine blank;
            blank.group = lines.last().group;
            lines << blank;
        }
        IniLine header;
        header.group = group;
        header.raw = QLatin1Char('[') + group + QLatin1Char(']');
        lines << header;
        lines << l;
    };

    QStringList added;
    for (const IniLine &l : std::as_const(lines))
        if (l.group == QLatin1String("Added Associations") && l.key == mimeType)
            added = splitList(l.value);
    added.removeAll(id);
    added.prepend(id);

    set(QStringLiteral("Default Applications"), mimeType, id + QLatin1Char(';'));
    set(QStringLiteral("Added Associations"), mimeType, added.join(QLatin1Char(';')) + QLatin1Char(';'));

    QDir().mkpath(m_dirs.configHome);
    QSaveFile f(path);
    // Binary, not Text: freedesktop files are LF-only, and Text mode would
    // write CRLF where the platform's newline is that.
    if (!f.open(QIODevice::WriteOnly)) {
        if (error) *error = f.errorString();
        return false;
    }
    QTextStream out(&f);
    for (const IniLine &l : std::as_const(lines)) out << l.raw << '\n';
    out.flush();
    if (!f.commit()) {
        if (error) *error = f.errorString();
        return false;
    }
    return true;
}

}  // namespace anyfile::xdg
