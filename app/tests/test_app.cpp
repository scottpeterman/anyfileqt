// app/tests/test_app.cpp
//
// The application layer, offscreen: panes, the proxy's ordering and filter,
// navigation history, the drop rules, paste through the queue, and settings.
//
//   QT_QPA_PLATFORM=offscreen anyfile_app_tests [substr]
#include <QApplication>
#include <QThread>

#include <cstdio>
#include <QElapsedTimer>
#include <QFileSystemModel>
#include <QHash>
#include <QLocale>
#include <QMimeData>
#include <QSettings>
#include <QTemporaryDir>
#include <QTreeView>

#include <functional>
#include <memory>

#include "anyfile/clipboard.h"
#include "anyfile/operationqueue.h"
#include "app/dropaction.h"
#include "app/filepane.h"
#include "app/fsproxy.h"
#ifdef Q_OS_WIN
#include <windows.h>  // SetFileAttributesW, for the hidden-folder case
#endif

#include "app/aboutdialog.h"
#include "app/mainwindow.h"
#include "app/navpane.h"
#include "app/opspanel.h"
#include "app/platform/platform.h"
#include "app/propertiesdialog.h"
#include "app/settings.h"
#include "fixtures.h"
#include "harness.h"

using namespace anyfile;

namespace {

// QFileSystemModel loads on its own thread; everything visible waits on it.
bool waitFor(const std::function<bool()> &cond, int ms = 5000) {
    QElapsedTimer t;
    t.start();
    while (!cond()) {
        if (t.elapsed() > ms) return false;
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return true;
}

}  // namespace

TEST(pane_lists_folders_first_in_natural_order) {
    QTemporaryDir t;
    QDir(t.path()).mkdir("b_dir");
    QDir(t.path()).mkdir("C_dir");
    fx::put(t.path() + "/a_file.txt", "a");
    fx::put(t.path() + "/file10.txt", "x");
    fx::put(t.path() + "/file2.txt", "x");

    FilePane p;
    CHECK(p.setPath(t.path()));
    CHECK(waitFor([&] { return p.visibleNames().size() == 5; }));
    // Folders first on every platform -- QFileSystemModel alone would mix
    // them in on macOS -- case-insensitive, and file2 before file10.
    CHECK_EQ(p.visibleNames(),
             (QStringList{"b_dir", "C_dir", "a_file.txt", "file2.txt", "file10.txt"}));
}

TEST(pane_search_filters_only_the_folder_on_screen) {
    QTemporaryDir t;
    fx::put(t.path() + "/alpha.txt", "a");
    fx::put(t.path() + "/beta.txt", "b");
    fx::put(t.path() + "/alphabet.md", "c");

    FilePane p;
    p.setPath(t.path());
    CHECK(waitFor([&] { return p.visibleNames().size() == 3; }));
    p.proxy()->setNameFilter("ALPHA");
    CHECK(waitFor([&] { return p.visibleNames().size() == 2; }));
    // The root survived the filter. A filter applied at every depth would have
    // removed an ancestor of this folder and with it the root index.
    CHECK(p.detailsView()->rootIndex().isValid());
    CHECK_EQ(p.visibleNames(), (QStringList{"alpha.txt", "alphabet.md"}));
}

TEST(pane_history_back_forward_up) {
    QTemporaryDir t;
    QDir().mkpath(t.path() + "/one/two");
    const QString one = QDir::cleanPath(t.path() + "/one");
    const QString two = QDir::cleanPath(t.path() + "/one/two");

    FilePane p;
    p.setPath(t.path());
    p.setPath(one);
    p.setPath(two);
    CHECK(p.canGoBack());
    CHECK(!p.canGoForward());
    p.back();
    CHECK_EQ(p.path(), one);
    CHECK(p.canGoForward());
    p.forward();
    CHECK_EQ(p.path(), two);
    p.up();
    CHECK_EQ(p.path(), one);
    // Up selects the folder you came from.
    CHECK(waitFor([&] { return p.selectedPaths() == QStringList{two}; }));
}

TEST(pane_rejects_a_missing_folder_and_stays_put) {
    QTemporaryDir t;
    FilePane p;
    p.setPath(t.path());
    CHECK(!p.setPath(t.path() + "/nope"));
    CHECK_EQ(p.path(), QDir::cleanPath(t.path()));
}

TEST(pane_relative_address_is_inside_the_current_folder) {
    QTemporaryDir t;
    QDir().mkpath(t.path() + "/sub");
    FilePane p;
    p.setPath(t.path());
    CHECK(p.setPath("sub"));
    CHECK_EQ(p.path(), QDir::cleanPath(t.path() + "/sub"));
}

TEST(pane_new_folder_is_created_selected_and_numbered) {
    QTemporaryDir t;
    FilePane p;
    p.show();
    p.setPath(t.path());
    const QString a = p.newFolder();
    CHECK_EQ(QFileInfo(a).fileName(), QString("New folder"));
    CHECK(QFileInfo(a).isDir());
    CHECK(waitFor([&] { return p.selectedPaths() == QStringList{a}; }));
    const QString b = p.newFolder();
    CHECK_EQ(QFileInfo(b).fileName(), QString("New folder (2)"));
}

TEST(pane_rename_in_place_renames_on_disk) {
    QTemporaryDir t;
    fx::put(t.path() + "/old.txt", "o");
    FilePane p;
    p.setPath(t.path());
    CHECK(waitFor([&] { return p.visibleNames() == QStringList{"old.txt"}; }));
    const QModelIndex idx = p.proxy()->index(0, 0, p.detailsView()->rootIndex());
    CHECK(p.proxy()->setData(idx, "new.txt", Qt::EditRole));
    CHECK(fx::exists(t.path() + "/new.txt"));
    CHECK(!fx::exists(t.path() + "/old.txt"));
}

TEST(pane_refresh_keeps_folder_selection_and_history) {
    QTemporaryDir t;
    QDir().mkpath(t.path() + "/sub");
    fx::put(t.path() + "/sub/a.txt", "a");
    fx::put(t.path() + "/sub/b.txt", "b");
    const QString sub = QDir::cleanPath(t.path() + "/sub");
    FilePane p;
    p.setPath(t.path());
    p.setPath(sub);
    CHECK(waitFor([&] { return p.visibleNames().size() == 2; }));
    p.selectPaths({sub + "/b.txt"});
    CHECK(waitFor([&] { return p.selectedPaths() == QStringList{sub + "/b.txt"}; }));
    // A file the watcher may not have reported yet: refresh must show it.
    fx::put(t.path() + "/sub/c.txt", "c");
    p.refresh();
    CHECK_EQ(p.path(), sub);
    CHECK(waitFor([&] { return p.visibleNames().size() == 3; }));
    CHECK(waitFor([&] { return p.selectedPaths() == QStringList{sub + "/b.txt"}; }));
    p.back();
    CHECK_EQ(p.path(), QDir::cleanPath(t.path()));  // refresh added no history entry
}

#ifndef Q_OS_WIN
TEST(pane_hidden_items_toggle) {
    QTemporaryDir t;
    fx::put(t.path() + "/.secret", "s");
    fx::put(t.path() + "/plain", "p");
    FilePane p;
    p.setPath(t.path());
    CHECK(waitFor([&] { return p.visibleNames() == QStringList{"plain"}; }));
    p.setShowHidden(true);
    CHECK(waitFor([&] { return p.visibleNames().size() == 2; }));
}
#endif

TEST(proxy_shows_explorer_sizes_and_readable_types) {
    QLocale::setDefault(QLocale(QLocale::English, QLocale::UnitedStates));
    QTemporaryDir t;
    QDir(t.path()).mkdir("folder");
    fx::put(t.path() + "/notes.txt", QByteArray(1812, 'x'));
    fx::put(t.path() + "/capture.pcapzz", "x");
    FilePane p;
    p.setPath(t.path());
    CHECK(waitFor([&] { return p.visibleNames().size() == 3; }));
    const QModelIndex root = p.detailsView()->rootIndex();
    QHash<QString, QPair<QString, QString>> row;  // name -> (type, size)
    for (int r = 0; r < 3; ++r) {
        const auto *m = p.proxy();
        row[m->index(r, 0, root).data().toString()] = {m->index(r, 2, root).data().toString(),
                                                       m->index(r, 1, root).data().toString()};
    }
    CHECK_EQ(row["notes.txt"].second, QString("2 KB"));  // whole KB, rounded up
    CHECK_EQ(row["folder"].second, QString());           // folders have no size
    CHECK(!row["notes.txt"].first.contains('/'));          // a description, not text/plain
    CHECK(!row["notes.txt"].first.isEmpty());
#ifndef Q_OS_WIN
    CHECK_EQ(row["folder"].first, QString("File folder"));
    // From the curated table, so it is the same on Linux and macOS -- the
    // Mac's built-in MIME database has no descriptions to fall back on.
    CHECK_EQ(row["notes.txt"].first, QString("Text Document"));
    CHECK_EQ(row["capture.pcapzz"].first, QString("PCAPZZ File"));
#endif
    QLocale::setDefault(QLocale::c());
}

TEST(properties_counts_a_folder_live) {
    QTemporaryDir t;
    fx::put(t.path() + "/proj/a.txt", QByteArray(1000, 'a'));
    fx::put(t.path() + "/proj/sub/b.txt", QByteArray(2000, 'b'));
    PropertiesDialog d({t.path() + "/proj"});
    CHECK(d.scanner() != nullptr);
    CHECK(waitFor([&] { return d.scanner()->totals().done; }));
    QCoreApplication::processEvents();
    CHECK_EQ(d.containsText(), QString("2 Files, 1 Folders"));
    CHECK(d.sizeText().startsWith("2.92 KB"));
#ifndef Q_OS_WIN
    CHECK_EQ(d.typeText(), QString("File folder"));
#endif
}

TEST(properties_multi_selection_summarises) {
    QTemporaryDir t;
    fx::put(t.path() + "/a.txt", "a");
    fx::put(t.path() + "/b.txt", "bb");
    PropertiesDialog d({t.path() + "/a.txt", t.path() + "/b.txt"});
    CHECK(waitFor([&] { return d.scanner()->totals().done; }));
    CHECK(d.typeText().startsWith("All of type"));
    CHECK(d.sizeText().startsWith("3 bytes"));
}

TEST(properties_rename_applies) {
    QTemporaryDir t;
    fx::put(t.path() + "/old.txt", "o");
    PropertiesDialog d({t.path() + "/old.txt"});
    d.setNameForTest("new.txt");
    CHECK(d.applyChanges());
    CHECK(fx::exists(t.path() + "/new.txt"));
    CHECK(!fx::exists(t.path() + "/old.txt"));
}

#ifndef Q_OS_WIN
TEST(properties_permissions_grid_chmods) {
    QTemporaryDir t;
    fx::put(t.path() + "/key", "k");
    QFile::setPermissions(t.path() + "/key", QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                                 QFileDevice::ReadGroup | QFileDevice::ReadOther);
    PropertiesDialog d({t.path() + "/key"});
    CHECK(d.modeText().contains("644"));
    d.setPermissionBitForTest(1, 0, false);  // group read off
    d.setPermissionBitForTest(2, 0, false);  // others read off
    CHECK(d.modeText().contains("-rw-------"));
    CHECK(d.applyChanges());
    CHECK_EQ(int(QFileInfo(t.path() + "/key").permissions() &
                 (QFileDevice::ReadGroup | QFileDevice::ReadOther)),
             0);
}
#endif

TEST(proxy_uses_explorer_column_names) {
    FilePane p;
    const QAbstractItemModel *m = p.proxy();
    CHECK_EQ(m->headerData(3, Qt::Horizontal).toString(), QString("Date modified"));
    CHECK_EQ(m->headerData(2, Qt::Horizontal).toString(), QString("Type"));
}

TEST(drop_rules_follow_the_platform) {
    QList<VolumeInfo> vols;
    VolumeInfo root;
    root.root = "/";
    VolumeInfo usb;
    usb.root = "/media/usb";
    vols << root << usb;

    const QStringList src{"/home/me/a.txt"};
    CHECK_EQ(int(chooseDropAction(src, "/home/me/dir", Qt::NoModifier, vols)),
             int(Qt::MoveAction));
    CHECK_EQ(int(chooseDropAction(src, "/media/usb/x", Qt::NoModifier, vols)),
             int(Qt::CopyAction));
#ifdef Q_OS_MACOS
    CHECK_EQ(int(chooseDropAction(src, "/home/me/dir", Qt::AltModifier, vols)),
             int(Qt::CopyAction));
    CHECK_EQ(int(chooseDropAction(src, "/media/usb/x", Qt::ControlModifier, vols)),
             int(Qt::MoveAction));
#else
    CHECK_EQ(int(chooseDropAction(src, "/home/me/dir", Qt::ControlModifier, vols)),
             int(Qt::CopyAction));
    CHECK_EQ(int(chooseDropAction(src, "/media/usb/x", Qt::ShiftModifier, vols)),
             int(Qt::MoveAction));
#endif
    // Unknown volume on either end: keep the original.
    CHECK_EQ(int(chooseDropAction(src, "/home/me/dir", Qt::NoModifier, {})),
             int(Qt::CopyAction));
}

TEST(drop_onto_own_folder_or_into_itself_is_ignored) {
    CHECK(isPointlessDrop({"/a/x.txt", "/a/y.txt"}, "/a"));
    CHECK(isPointlessDrop({"/a/dir"}, "/a/dir"));
    CHECK(isPointlessDrop({"/a/dir"}, "/a/dir/sub"));
    CHECK(!isPointlessDrop({"/a/x.txt"}, "/b"));
    CHECK(!isPointlessDrop({"/a/dir"}, "/a/dir2"));  // a prefix, not a parent
}

TEST(navpane_lists_volumes) {
    NavPane n;
    VolumeInfo a;
    a.root = "/";
    a.name = "File System";
    VolumeInfo b;
    b.root = "/Volumes/USB";
    b.name = "USB";
    n.setVolumes({a, b});
    CHECK_EQ(n.volumeRoots(), (QStringList{"/", "/Volumes/USB"}));
    n.setVolumes({a});
    CHECK_EQ(n.volumeRoots(), QStringList{"/"});
}

TEST(window_paste_copies_and_a_cut_moves) {
    QTemporaryDir cfg, t;
    qputenv("ANYFILEQT_CONFIG_DIR", cfg.path().toLocal8Bit());
    fx::put(t.path() + "/src/keep.txt", "K");
    fx::put(t.path() + "/src/move.txt", "M");
    QDir().mkpath(t.path() + "/dst");

    Settings s;
    MainWindow w(&s);
    w.operationsPanel()->setAutoAnswer(ConflictChoice::Skip);
    bool idle = false;
    QObject::connect(w.queue(), &OperationQueue::idle, [&] { idle = true; });

    std::unique_ptr<QMimeData> copy(makeClipboardData({t.path() + "/src/keep.txt"}, false));
    CHECK(w.pasteInto(copy.get(), t.path() + "/dst") != nullptr);
    std::unique_ptr<QMimeData> cut(makeClipboardData({t.path() + "/src/move.txt"}, true));
    CHECK(w.pasteInto(cut.get(), t.path() + "/dst") != nullptr);
    CHECK(waitFor([&] { return idle && !w.queue()->isBusy(); }));

    CHECK_EQ(fx::get(t.path() + "/dst/keep.txt"), QByteArray("K"));
    CHECK(fx::exists(t.path() + "/src/keep.txt"));
    CHECK_EQ(fx::get(t.path() + "/dst/move.txt"), QByteArray("M"));
    CHECK(!fx::exists(t.path() + "/src/move.txt"));
}

TEST(window_conflict_is_answered_through_the_panel) {
    QTemporaryDir cfg, t;
    qputenv("ANYFILEQT_CONFIG_DIR", cfg.path().toLocal8Bit());
    fx::put(t.path() + "/src/a.txt", "new");
    fx::put(t.path() + "/dst/a.txt", "old");

    Settings s;
    MainWindow w(&s);
    w.operationsPanel()->setAutoAnswer(ConflictChoice::KeepBoth);
    bool idle = false;
    QObject::connect(w.queue(), &OperationQueue::idle, [&] { idle = true; });
    std::unique_ptr<QMimeData> copy(makeClipboardData({t.path() + "/src/a.txt"}, false));
    w.pasteInto(copy.get(), t.path() + "/dst");
    CHECK(waitFor([&] { return idle; }));
    CHECK_EQ(fx::get(t.path() + "/dst/a.txt"), QByteArray("old"));
    CHECK_EQ(fx::get(t.path() + "/dst/a (2).txt"), QByteArray("new"));
}

TEST(window_settings_restore_paths_and_layout) {
    QTemporaryDir cfg, t;
    qputenv("ANYFILEQT_CONFIG_DIR", cfg.path().toLocal8Bit());
    QDir().mkpath(t.path() + "/left");
    QDir().mkpath(t.path() + "/right");
    {
        Settings s;
        MainWindow w(&s);
        w.pane(0)->setPath(t.path() + "/left");
        w.pane(1)->setPath(t.path() + "/right");
        w.pane(1)->setViewMode(FilePane::ViewMode::Icons);
        w.setDualPane(false);
        w.saveSettings();
    }
    CHECK(QFileInfo(Settings::configPath()).exists());
    Settings s;
    MainWindow w(&s);
    CHECK_EQ(w.pane(0)->path(), QDir::cleanPath(t.path() + "/left"));
    CHECK_EQ(w.pane(1)->path(), QDir::cleanPath(t.path() + "/right"));
    CHECK(w.pane(1)->viewMode() == FilePane::ViewMode::Icons);
    CHECK(!w.isDualPane());
}

TEST(window_restores_home_when_saved_folder_is_gone) {
    QTemporaryDir cfg;
    qputenv("ANYFILEQT_CONFIG_DIR", cfg.path().toLocal8Bit());
    {
        QSettings raw(Settings::configPath(), QSettings::IniFormat);
        raw.setValue("pane0/path", "/definitely/not/here");
    }
    Settings s;
    MainWindow w(&s);
    CHECK_EQ(w.pane(0)->path(), QDir::cleanPath(QDir::homePath()));
}

// --- the folder tree ------------------------------------------------------------

namespace {

// A NavPane whose only volume is a scratch folder, so the tests see a tree
// they built rather than the machine's.
VolumeInfo fakeVolume(const QString &root) {
    VolumeInfo v;
    v.root = QDir::cleanPath(root);
    v.name = QStringLiteral("Scratch");
    v.fsType = QStringLiteral("ext4");
    return v;
}

}  // namespace

TEST(navtree_reveal_expands_down_to_the_folder) {
    QTemporaryDir t;
    const QString r = QDir::cleanPath(t.path());
    QDir().mkpath(r + "/a/b/c");
    QDir().mkpath(r + "/a/b2");
    QDir().mkpath(r + "/z");
    NavPane nav;
    nav.setVolumes({fakeVolume(r)});
    nav.revealPath(r + "/a/b/c");
    CHECK(waitFor([&] { return nav.currentPath() == r + "/a/b/c"; }));
    CHECK_EQ(nav.childNames(nav.itemForPath(r)), (QStringList{"a", "z"}));
    CHECK_EQ(nav.childNames(nav.itemForPath(r + "/a")), (QStringList{"b", "b2"}));
    // Look-ahead: c and b2 have no subfolders, so no arrow and no rows.
    // The arrows come from the second pass of each listing, which can still
    // be out when the selection lands.
    CHECK(waitFor([&] { return nav.isIdle(); }));
    CHECK_EQ(nav.itemForPath(r + "/a/b/c")->childCount(), 0);
    CHECK_EQ(nav.itemForPath(r + "/a/b2")->childCount(), 0);
    // z was never opened: one placeholder row at most, no listing.
    CHECK_EQ(nav.childNames(nav.itemForPath(r + "/z")), QStringList());
}

TEST(navtree_sorts_naturally_and_skips_files) {
    QTemporaryDir t;
    const QString r = QDir::cleanPath(t.path());
    QDir().mkpath(r + "/dir10");
    QDir().mkpath(r + "/dir2");
    QDir().mkpath(r + "/Dir1");
    fx::put(r + "/file.txt", "f");
    NavPane nav;
    nav.setVolumes({fakeVolume(r)});
    nav.itemForPath(r)->setExpanded(true);
    CHECK(waitFor([&] { return nav.childNames(nav.itemForPath(r)).size() == 3; }));
    CHECK_EQ(nav.childNames(nav.itemForPath(r)), (QStringList{"Dir1", "dir2", "dir10"}));
}

TEST(navtree_follows_changes_without_collapsing) {
    QTemporaryDir t;
    const QString r = QDir::cleanPath(t.path());
    QDir().mkpath(r + "/keep/inner");
    QDir().mkpath(r + "/gone");
    NavPane nav;
    nav.setVolumes({fakeVolume(r)});
    nav.revealPath(r + "/keep/inner");
    CHECK(waitFor([&] { return nav.currentPath() == r + "/keep/inner"; }));

    QDir().mkpath(r + "/new");
    QDir(r).rmdir("gone");
    CHECK(waitFor([&] { return nav.childNames(nav.itemForPath(r)) == QStringList{"keep", "new"}; }));
    CHECK(nav.itemForPath(r + "/keep")->isExpanded());
    CHECK_EQ(nav.currentPath(), r + "/keep/inner");

    // A closed folder that gains its first subfolder is not watched; it gets
    // its arrow when it is clicked.
    QDir().mkpath(r + "/new/sub");
    emit nav.itemClicked(nav.itemForPath(r + "/new"), 0);
    CHECK(waitFor([&] { return nav.itemForPath(r + "/new")->childCount() == 1; }));
}

TEST(navtree_hidden_toggle) {
    QTemporaryDir t;
    const QString r = QDir::cleanPath(t.path());
    QDir().mkpath(r + "/.secret");
    QDir().mkpath(r + "/plain");
#ifdef Q_OS_WIN
    // Hidden on Windows is an attribute, not a leading dot.
    SetFileAttributesW(reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(r + "/.secret").utf16()),
                       FILE_ATTRIBUTE_HIDDEN);
#endif
    NavPane nav;
    nav.setVolumes({fakeVolume(r)});
    nav.itemForPath(r)->setExpanded(true);
    CHECK(waitFor([&] { return nav.childNames(nav.itemForPath(r)) == QStringList{"plain"}; }));
    nav.setShowHidden(true);
    CHECK(waitFor([&] {
        return nav.childNames(nav.itemForPath(r)) == QStringList{".secret", "plain"};
    }));
}

TEST(navtree_volume_change_keeps_open_rows) {
    QTemporaryDir t, u;
    const QString r = QDir::cleanPath(t.path());
    QDir().mkpath(r + "/a/b");
    NavPane nav;
    nav.setVolumes({fakeVolume(r)});
    nav.revealPath(r + "/a/b");
    CHECK(waitFor([&] { return nav.currentPath() == r + "/a/b"; }));
    // Settled first -- the selection can land before the look-ahead pass of
    // the last listing returns -- so that idle below means the volume change
    // started no listing of its own.
    CHECK(waitFor([&] { return nav.isIdle(); }));
    nav.setVolumes({fakeVolume(r), fakeVolume(u.path())});  // a stick arrives
    CHECK(nav.itemForPath(r + "/a") && nav.itemForPath(r + "/a")->isExpanded());
    CHECK_EQ(nav.currentPath(), r + "/a/b");  // synchronously: nothing relisted
    CHECK(nav.isIdle());
    CHECK_EQ(nav.volumeRoots(), (QStringList{r, QDir::cleanPath(u.path())}));
}

TEST(navtree_click_navigates_and_window_follows_the_pane) {
    QTemporaryDir cfg, t;
    qputenv("ANYFILEQT_CONFIG_DIR", cfg.path().toLocal8Bit());
    const QString r = QDir::cleanPath(t.path());
    QDir().mkpath(r + "/one/two");
    Settings s;
    MainWindow w(&s);
    CHECK(!w.isDualPane());  // Explorer's layout on a first run
    // The window's own volume scan reports the real disks once, off-thread.
    // Waiting for it first keeps it from replacing the scratch volume below
    // halfway through the case -- on macOS the real root then wins, and the
    // scratch folder under /var, a hidden folder, is not in its tree.
    CHECK(waitFor([&] { return !w.navPane()->volumeRoots().isEmpty(); }, 10000));
    w.navPane()->setVolumes({fakeVolume(r)});

    // The pane moves; the tree follows.
    CHECK(w.activePane()->setPath(r + "/one/two"));
    CHECK(waitFor([&] { return w.navPane()->currentPath() == r + "/one/two"; }));

    // The tree is clicked; the pane follows.
    emit w.navPane()->itemClicked(w.navPane()->itemForPath(r + "/one"), 0);
    CHECK_EQ(w.activePane()->path(), r + "/one");
    CHECK_EQ(w.navPane()->currentPath(), r + "/one");
}

TEST(navtree_a_stalled_look_ahead_does_not_hold_up_the_names) {
    QTemporaryDir t;
    const QString r = QDir::cleanPath(t.path());
    QDir().mkpath(r + "/Desktop/inner");
    QDir().mkpath(r + "/Documents");
    NavPane::setLookAheadDelayForTests(3000);
    NavPane nav;
    nav.setVolumes({fakeVolume(r)});
    nav.revealPath(r + "/Documents");
    QElapsedTimer w;
    w.start();
    CHECK(waitFor([&] { return nav.currentPath() == r + "/Documents"; }, 1500));
    CHECK(w.elapsed() < 1500);
    CHECK(!nav.isIdle());  // the look-ahead is still out
    NavPane::setLookAheadDelayForTests(0);
    CHECK(waitFor([&] { return nav.isIdle(); }, 6000));
    // Then the arrows settle: Documents has no subfolders, Desktop does.
    CHECK_EQ(nav.itemForPath(r + "/Documents")->childCount(), 0);
    CHECK(nav.itemForPath(r + "/Desktop")->childCount() > 0);
}

TEST(navtree_unreadable_folder_shows_no_rows) {
    QTemporaryDir t;
    const QString r = QDir::cleanPath(t.path());
    QDir().mkpath(r + "/locked/inside");
    QFile::setPermissions(r + "/locked", QFileDevice::Permissions());
    NavPane nav;
    nav.setVolumes({fakeVolume(r)});
    nav.revealPath(r + "/locked");
    CHECK(waitFor([&] { return nav.currentPath() == r + "/locked"; }));
    nav.itemForPath(r + "/locked")->setExpanded(true);
    CHECK(waitFor([&] { return nav.isIdle(); }));
    QFile::setPermissions(r + "/locked", QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                             QFileDevice::ExeOwner);
    // As root the folder is readable whatever its mode; elsewhere it is empty.
    CHECK(nav.childNames(nav.itemForPath(r + "/locked")).size() <= 1);
}

// --- compress and extract from the window ---------------------------------------

namespace {

QAction *actionNamed(QWidget *w, const QString &text) {
    for (QAction *a : w->actions())
        if (a->text() == text) return a;
    return nullptr;
}

}  // namespace

TEST(window_compress_then_extract_through_the_queue) {
    QTemporaryDir cfg, t;
    qputenv("ANYFILEQT_CONFIG_DIR", cfg.path().toLocal8Bit());
    const QString r = QDir::cleanPath(t.path());
    fx::put(r + "/site/index.html", "<p>hi</p>");
    fx::put(r + "/site/css/app.css", "p{}");
    Settings s;
    MainWindow w(&s);
    FilePane *p = w.activePane();
    CHECK(p->setPath(r));
    CHECK(waitFor([&] { return p->visibleNames().contains("site"); }));
    p->selectPaths({r + "/site"});
    CHECK(waitFor([&] { return p->selectedPaths() == QStringList{r + "/site"}; }));

    QAction *zip = actionNamed(&w, "Compress to ZIP file");
    CHECK(zip && zip->isEnabled());
    zip->trigger();
    CHECK(waitFor([&] { return !w.queue()->isBusy() && fx::exists(r + "/site.zip"); }));
    // The new archive is selected, as Explorer leaves it.
    CHECK(waitFor([&] { return p->selectedPaths() == QStringList{r + "/site.zip"}; }));

    QAction *here = actionNamed(&w, "Extract here");
    CHECK(here && here->isEnabled());
    here->trigger();
    // One folder at the top, and "site" is taken: "site (2)".
    CHECK(waitFor([&] { return !w.queue()->isBusy() && fx::exists(r + "/site (2)/css/app.css"); }));
    CHECK_EQ(fx::get(r + "/site (2)/index.html"), QByteArray("<p>hi</p>"));
    CHECK(waitFor([&] { return p->selectedPaths() == QStringList{r + "/site (2)"}; }));
}

// --- about and licenses ---------------------------------------------------------

TEST(about_shows_qt_and_every_license_is_compiled_in) {
    AboutDialog about;
    CHECK(about.hasQtLogo());  // Qt's own logo, from QtWidgets' resources
    // The app icon, compiled in at every size it is drawn at.
    const QIcon icon = appIcon();
    CHECK(!icon.isNull());
    CHECK_EQ(icon.availableSizes().size(), 8);
    CHECK_EQ(icon.pixmap(16, 16).width(), 16);
    LicensesDialog lic;
    const QStringList titles = lic.titles();
    CHECK_EQ(titles.size(), 8);
    // Each one there, and the right text under the right title.
    const QStringList marks = {"libarchive 3.8.11", "GNU GENERAL PUBLIC LICENSE", "GNU LESSER GENERAL PUBLIC LICENSE",
                               "Tim Kientzle", "Jean-loup Gailly", "Julian Seward", "with or without fee is hereby granted", "Meta Platforms"};
    for (int i = 0; i < titles.size(); ++i) {
        const QString text = lic.textFor(i);
        if (!text.contains(marks.at(i), Qt::CaseInsensitive))
            std::fprintf(stderr, "  %s lacks \"%s\"\n", qPrintable(titles.at(i)), qPrintable(marks.at(i)));
        CHECK(text.contains(marks.at(i), Qt::CaseInsensitive));
    }
}

// --- running programs (Linux) ---------------------------------------------------

#if !defined(Q_OS_WIN) && !defined(Q_OS_MACOS)
namespace {

void putExec(const QString &path, const QByteArray &data) {
    fx::put(path, data);
    QFile::setPermissions(path, QFile::permissions(path) | QFileDevice::ExeOwner | QFileDevice::ExeUser);
}

// A script that records the folder it ran in, so a run can be seen.
QByteArray marker(const QString &out) {
    return "#!/bin/sh\npwd > '" + out.toUtf8() + "'\n";
}

struct EnvVar {
    QByteArray name, old;
    EnvVar(const char *n, const QString &v) : name(n), old(qgetenv(n)) { qputenv(n, v.toLocal8Bit()); }
    ~EnvVar() {
        if (old.isEmpty()) qunsetenv(name.constData());
        else qputenv(name.constData(), old);
    }
};

}  // namespace

TEST(run_executable_kinds) {
    using platform::Executable;
    QTemporaryDir t;
    const QString d = t.path();
    QFile::copy("/bin/true", d + "/prog");
    QFile::setPermissions(d + "/prog", QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    QFile::copy("/bin/true", d + "/prog-noexec");
    QFile::setPermissions(d + "/prog-noexec", QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    putExec(d + "/tool.sh", "#!/bin/sh\necho hi\n");
    putExec(d + "/notes.txt", "just text that lost its mode bits\n");
    QFile::link(d + "/tool.sh", d + "/tool-link");
    QDir().mkpath(d + "/folder");

    CHECK(platform::executableKind(d + "/prog") == Executable::Binary);
    CHECK(platform::executableKind(d + "/prog-noexec") == Executable::No);
    CHECK(platform::executableKind(d + "/tool.sh") == Executable::Script);
    CHECK(platform::executableKind(d + "/tool-link") == Executable::Script);
    CHECK(platform::executableKind(d + "/notes.txt") == Executable::No);
    CHECK(platform::executableKind(d + "/folder") == Executable::No);
}

TEST(run_double_click_script_follows_the_choice) {
    QTemporaryDir t;
    const QString d = QDir::cleanPath(t.path());
    QDir().mkpath(d + "/bin dir");
    const QString script = d + "/bin dir/go.sh";
    const QString out = d + "/ran.txt";
    putExec(script, marker(out));

    FilePane p;
    CHECK(p.setPath(d + "/bin dir"));
    CHECK(waitFor([&] { return p.visibleNames().contains("go.sh"); }));
    p.selectPaths({script});
    CHECK(waitFor([&] { return p.selectedPaths() == QStringList{script}; }));

    QString asked;
    FilePane::ScriptChoice answer = FilePane::ScriptChoice::Cancel;
    p.setScriptPrompt([&](const QString &path) {
        asked = path;
        return answer;
    });

    p.openSelected();  // Cancel: asked, nothing run
    CHECK_EQ(asked, script);
    QThread::msleep(300);
    CHECK(!fx::exists(out));

    answer = FilePane::ScriptChoice::Run;  // runs, in its own folder
    p.openSelected();
    CHECK(waitFor([&] { return fx::get(out).trimmed() == (d + "/bin dir").toUtf8(); }, 5000));

    // In a terminal: a stand-in that drops the "-e" and runs the command.
    // A real terminal gives the program a tty of its own; the stand-in gives
    // it /dev/null, so the closing "Press Enter" read ends at once.
    QFile::remove(out);
    putExec(d + "/fake-term", "#!/bin/sh\nshift\nexec \"$@\" </dev/null >/dev/null 2>&1\n");
    EnvVar term("TERMINAL", d + "/fake-term");
    CHECK_EQ(platform::terminalCommand(), (QStringList{d + "/fake-term", "-e"}));
    answer = FilePane::ScriptChoice::RunInTerminal;
    p.openSelected();
    CHECK(waitFor([&] { return fx::get(out).trimmed() == (d + "/bin dir").toUtf8(); }, 5000));
}

TEST(run_terminal_flags_follow_the_terminal) {
    QTemporaryDir t;
    // $TERMINAL naming a known terminal takes that terminal's flag.
    putExec(t.path() + "/gnome-terminal", "#!/bin/sh\n");
    EnvVar term("TERMINAL", t.path() + "/gnome-terminal");
    CHECK_EQ(platform::terminalCommand(), (QStringList{t.path() + "/gnome-terminal", "--"}));
}
#endif

int main(int argc, char **argv) {
    QTemporaryDir cfg;
    qputenv("ANYFILEQT_CONFIG_DIR", cfg.path().toLocal8Bit());
    QApplication app(argc, argv);
    return harness::run(argc > 1 ? argv[1] : nullptr);
}
