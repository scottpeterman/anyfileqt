// app/tests/test_openwith.cpp
//
// Open with. The freedesktop logic (xdgapps) against scratch XDG trees on
// every platform; on Linux, the real platform layer end to end, launching a
// .desktop entry that copies the file so the launch can be seen.
#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QListWidget>
#include <QTemporaryDir>

#include <functional>

#include "app/openwithdialog.h"
#include "app/platform/openwith.h"
#include "app/platform/xdgapps.h"
#include "fixtures.h"
#include "harness.h"

using namespace anyfile;

namespace {

bool settle(const std::function<bool()> &cond, int ms = 5000) {
    QElapsedTimer t;
    t.start();
    while (!cond()) {
        if (t.elapsed() > ms) return false;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return true;
}

void desktop(const QString &path, const QString &body) {
    fx::put(path, ("[Desktop Entry]\nType=Application\n" + body).toUtf8());
}

QStringList ids(const QList<xdg::DesktopEntry> &l) {
    QStringList out;
    for (const xdg::DesktopEntry &e : l) out << e.id;
    return out;
}

struct Tree {
    QTemporaryDir t;
    xdg::Dirs dirs() const {
        xdg::Dirs d;
        d.configHome = t.path() + "/config";
        d.configDirs = {t.path() + "/etcxdg"};
        d.dataHome = t.path() + "/local";
        d.dataDirs = {t.path() + "/usr"};
        return d;
    }
};

}  // namespace

TEST(xdg_split_exec_follows_the_quoting_rules) {
    using L = QStringList;
    // In a variable, not inside CHECK_EQ: MSVC cannot stringify a raw string
    // literal that a macro argument contains.
    const char *quoted = R"("/opt/My App/bin/app" --name "a \"b\" \$HOME" %F)";
    const L want{"/opt/My App/bin/app", "--name", "a \"b\" $HOME", "%F"};
    CHECK_EQ(*xdg::splitExec(QString::fromUtf8(quoted)), want);
    CHECK_EQ(*xdg::splitExec("  gedit   %U  "), (L{"gedit", "%U"}));
    CHECK(!xdg::splitExec(R"(app "unterminated)").has_value());
}

TEST(xdg_expand_exec_field_codes) {
    xdg::DesktopEntry e;
    e.name = "Editor";
    e.icon = "accessories-text-editor";
    e.path = "/usr/share/applications/editor.desktop";
    const QStringList two{"/home/u/a b.txt", "/home/u/c.txt"};

    e.exec = "editor %F";
    CHECK_EQ(xdg::expandExec(e, two), (QList<QStringList>{{"editor", "/home/u/a b.txt", "/home/u/c.txt"}}));

    e.exec = "editor --file=%f";  // one run per file, the code inside a word
    CHECK_EQ(xdg::expandExec(e, two),
             (QList<QStringList>{{"editor", "--file=/home/u/a b.txt"}, {"editor", "--file=/home/u/c.txt"}}));

    e.exec = "editor %U";
    CHECK_EQ(xdg::expandExec(e, {"/home/u/a b.txt"}),
             (QList<QStringList>{{"editor", "file:///home/u/a%20b.txt"}}));

    e.exec = "editor %i --title=%c --desktop %k 100%% %d %f";
    CHECK_EQ(xdg::expandExec(e, {"/x.txt"}),
             (QList<QStringList>{{"editor", "--icon", "accessories-text-editor", "--title=Editor",
                                  "--desktop", "/usr/share/applications/editor.desktop", "100%",
                                  "/x.txt"}}));

    e.exec = "editor";  // no file code: the files are appended
    CHECK_EQ(xdg::expandExec(e, two), (QList<QStringList>{{"editor", "/home/u/a b.txt", "/home/u/c.txt"}}));
}

TEST(xdg_desktop_file_parsing) {
    Tree t;
    const QString p = t.t.path() + "/e.desktop";
    desktop(p, "Name=Editor\nName[de]=Texteditor\nExec=sh -c \"echo\\sok\" %f\n"
               "MimeType=text/plain;text/markdown;\nTerminal=true\nIcon=ed\n"
               "[Desktop Action new]\nName=Should not be read\n");
    const auto e = xdg::parseDesktopFile(p, "e.desktop", "de_DE");
    CHECK(e.has_value());
    CHECK_EQ(e->name, QString("Texteditor"));
    CHECK_EQ(e->exec, QString("sh -c \"echo ok\" %f"));
    CHECK_EQ(e->mimeTypes, (QStringList{"text/plain", "text/markdown"}));
    CHECK(e->terminal);
    CHECK_EQ(xdg::parseDesktopFile(p, "e.desktop", "fr_FR")->name, QString("Editor"));

    desktop(p, "Name=Link\nURL=https://example.org\n");  // no Exec
    CHECK(!xdg::parseDesktopFile(p, "e.desktop", {}).has_value());
}

TEST(xdg_apps_for_a_type_in_spec_order) {
    Tree t;
    const QString home = t.t.path() + "/local/applications";
    const QString sys = t.t.path() + "/usr/applications";
    desktop(home + "/editor.desktop", "Name=Editor\nExec=editor %f\nMimeType=text/plain;\n");
    desktop(sys + "/editor.desktop", "Name=System Editor\nExec=sysed %f\nMimeType=text/plain;\n");
    desktop(sys + "/viewer.desktop", "Name=Viewer\nExec=viewer %f\nMimeType=text/plain;\n");
    desktop(sys + "/alpha.desktop", "Name=Alpha\nExec=alpha %f\nMimeType=text/*;\n");
    desktop(sys + "/hidden.desktop", "Name=Hidden\nExec=h %f\nMimeType=text/plain;\nHidden=true\n");
    desktop(sys + "/gone.desktop", "Name=Gone\nExec=g %f\nTryExec=/no/such/program\nMimeType=text/plain;\n");
    desktop(sys + "/helper.desktop", "Name=Helper\nExec=hp %f\nNoDisplay=true\nMimeType=text/plain;\n");
    desktop(sys + "/kde/sub.desktop", "Name=Sub\nExec=sub %f\nMimeType=text/plain;\n");
    desktop(sys + "/added.desktop", "Name=Zed\nExec=zed %f\n");  // no MimeType: only via Added
    fx::put(t.t.path() + "/config/mimeapps.list",
            "[Default Applications]\ntext/plain=missing.desktop;viewer.desktop;\n"
            "[Removed Associations]\ntext/plain=kde-sub.desktop;\n");
    fx::put(t.t.path() + "/usr/applications/mimeapps.list",
            "[Added Associations]\ntext/plain=added.desktop;\n");

    xdg::Database db(t.dirs());
    const QList<xdg::DesktopEntry> apps = db.appsFor({"text/plain"});
    // The default; then Added; then by name. Not: the hidden, the one whose
    // TryExec is missing, the NoDisplay helper, the removed kde-sub.
    CHECK_EQ(ids(apps), (QStringList{"viewer.desktop", "added.desktop", "alpha.desktop", "editor.desktop"}));
    CHECK_EQ(apps.at(3).name, QString("Editor"));  // the user's copy hides the system one
    CHECK_EQ(db.defaultFor({"text/plain"})->id, QString("viewer.desktop"));
}

TEST(xdg_parent_types_and_fallback_default) {
    Tree t;
    const QString sys = t.t.path() + "/usr/applications";
    desktop(sys + "/py.desktop", "Name=PyIDE\nExec=py %f\nMimeType=text/x-python;\n");
    desktop(sys + "/text.desktop", "Name=Text\nExec=t %f\nMimeType=text/plain;\n");
    xdg::Database db(t.dirs());
    // No default named anywhere: the most preferred app for the most
    // specific type, then the parent's apps after it.
    const QStringList chain{"text/x-python", "text/plain"};
    CHECK_EQ(ids(db.appsFor(chain)), (QStringList{"py.desktop", "text.desktop"}));
    CHECK_EQ(db.defaultFor(chain)->id, QString("py.desktop"));

    fx::put(t.t.path() + "/config/mimeapps.list", "[Default Applications]\ntext/plain=text.desktop\n");
    // A default for the parent counts once the type itself has none.
    CHECK_EQ(db.defaultFor(chain)->id, QString("text.desktop"));
}

TEST(xdg_set_default_keeps_the_rest_of_the_file) {
    Tree t;
    const QString sys = t.t.path() + "/usr/applications";
    desktop(sys + "/a.desktop", "Name=A\nExec=a %f\nMimeType=text/plain;\n");
    desktop(sys + "/b.desktop", "Name=B\nExec=b %f\nMimeType=text/plain;\n");
    const QString list = t.t.path() + "/config/mimeapps.list";
    fx::put(list, "# mine\n[Default Applications]\nimage/png=viewer.desktop\ntext/plain=a.desktop;\n\n"
                  "[Added Associations]\ntext/plain=a.desktop;\n");

    xdg::Database db(t.dirs());
    QString err;
    CHECK(db.setDefault("text/plain", "b.desktop", &err));
    CHECK(db.setDefault("text/plain", "b.desktop", &err));  // twice: no duplicates
    CHECK_EQ(err, QString());
    CHECK_EQ(db.defaultFor({"text/plain"})->id, QString("b.desktop"));
    const QString out = QString::fromUtf8(fx::get(list));
    CHECK(out.startsWith("# mine\n[Default Applications]\nimage/png=viewer.desktop\ntext/plain=b.desktop;\n"));
    CHECK(out.contains("[Added Associations]\ntext/plain=b.desktop;a.desktop;\n"));

    // A file that did not exist, in a folder that did not either.
    Tree fresh;
    desktop(fresh.t.path() + "/usr/applications/a.desktop", "Name=A\nExec=a %f\n");
    xdg::Database db2(fresh.dirs());
    CHECK(db2.setDefault("text/plain", "a.desktop"));
    CHECK_EQ(db2.defaultFor({"text/plain"})->id, QString("a.desktop"));
}

#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
namespace {

// The real platform layer reads the XDG variables; point them at a scratch
// tree for one case and put them back.
struct XdgEnv {
    Tree t;
    QHash<QByteArray, QByteArray> saved;
    XdgEnv() {
        for (const char *v : {"XDG_CONFIG_HOME", "XDG_CONFIG_DIRS", "XDG_DATA_HOME", "XDG_DATA_DIRS",
                              "XDG_CURRENT_DESKTOP"})
            saved.insert(v, qgetenv(v));
        const xdg::Dirs d = t.dirs();
        qputenv("XDG_CONFIG_HOME", d.configHome.toLocal8Bit());
        qputenv("XDG_CONFIG_DIRS", d.configDirs.first().toLocal8Bit());
        qputenv("XDG_DATA_HOME", d.dataHome.toLocal8Bit());
        qputenv("XDG_DATA_DIRS", d.dataDirs.first().toLocal8Bit());
        qunsetenv("XDG_CURRENT_DESKTOP");
    }
    ~XdgEnv() {
        for (auto it = saved.cbegin(); it != saved.cend(); ++it) {
            if (it.value().isEmpty())
                qunsetenv(it.key().constData());
            else
                qputenv(it.key().constData(), it.value());
        }
    }
    QString path() const { return t.t.path(); }
};

}  // namespace

TEST(openwith_linux_lists_launches_and_sets_default) {
    XdgEnv env;
    const QString out = env.path() + "/out";
    QDir().mkpath(out);
    // A "copier" app: Exec copies the file into out/, one run per file, so a
    // launch leaves evidence. The path has a space, to prove the quoting.
    desktop(env.path() + "/usr/applications/copier.desktop",
            "Name=Copier\nExec=/bin/cp %f \"" + out + "\"\nMimeType=text/plain;\n");
    desktop(env.path() + "/usr/applications/other.desktop",
            "Name=Other\nExec=/bin/true %F\nMimeType=text/plain;\n");
    const QString a = env.path() + "/my notes.txt";
    const QString b = env.path() + "/todo.txt";
    fx::put(a, "A");
    fx::put(b, "B");

    QList<platform::AppInfo> apps = platform::appsForFiles({a});
    CHECK_EQ(apps.size(), 2);
    CHECK(apps.value(0).isDefault);  // nothing named: the first is the default
    CHECK_EQ(apps.value(0).name, QString("Copier"));
    CHECK(platform::appsForFiles({env.path()}).isEmpty());  // a folder

    QString err;
    CHECK(platform::openWith({a, b}, apps.value(0), &err));
    // On the CONTENT, not on the files appearing: cp creates the file before
    // it writes it, and a fast machine reads the empty file in between.
    CHECK(settle([&] { return fx::get(out + "/my notes.txt") == "A" && fx::get(out + "/todo.txt") == "B"; }));

    // Always use Other: it is the default from now on, first in the list.
    CHECK(platform::setDefaultApp(a, apps.value(1), &err));
    apps = platform::appsForFiles({a});
    CHECK_EQ(apps.value(0).name, QString("Other"));
    CHECK(apps.value(0).isDefault);
    CHECK(!apps.value(1).isDefault);

    // An app uninstalled since the menu was built says so.
    QFile::remove(env.path() + "/usr/applications/copier.desktop");
    QDir(env.path() + "/usr/applications").refresh();
    platform::AppInfo copier{"copier.desktop", "Copier", false};
    // The database re-reads when the folder's time changes; the removal did that.
    CHECK(!platform::openWith({a}, copier, &err));
    CHECK(err.contains("no longer installed"));
}

TEST(openwith_dialog_marks_the_default_and_the_always_box) {
    XdgEnv env;
    desktop(env.path() + "/usr/applications/a.desktop", "Name=Alpha\nExec=/bin/true %f\nMimeType=text/plain;\n");
    desktop(env.path() + "/usr/applications/b.desktop", "Name=Beta\nExec=/bin/true %f\nMimeType=text/plain;\n");
    fx::put(env.path() + "/config/mimeapps.list", "[Default Applications]\ntext/plain=b.desktop\n");
    const QString f = env.path() + "/n.txt";
    fx::put(f, "n");

    OpenWithDialog dlg({f});
    CHECK_EQ(dlg.list()->count(), 2);
    CHECK_EQ(dlg.list()->item(0)->text(), QString("Beta (default)"));
    CHECK_EQ(dlg.alwaysBox()->text(), QString("Always use this app to open .txt files"));
    CHECK(!dlg.alwaysBox()->isEnabled());  // the default is already the default
    dlg.list()->setCurrentRow(1);
    CHECK(dlg.alwaysBox()->isEnabled());
    dlg.alwaysBox()->setChecked(true);
    CHECK_EQ(dlg.chosen().name, QString("Alpha"));
}
#endif
