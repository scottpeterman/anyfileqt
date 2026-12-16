// app/navpane.h
//
// The navigation pane on the left, as Explorer's: Quick access (home and the
// standard user folders that exist) and This PC (the volumes VolumeMonitor
// reports; called Locations on macOS and Linux). Every folder in it expands
// into its subfolders, and the tree follows the active pane: navigating
// anywhere expands the tree down to that folder and selects it.
//
// LISTING IS OFF THE UI THREAD. A folder is listed on a worker when it is
// first expanded, in two passes: the names, delivered at once, then one level
// of look-ahead so a folder with no subfolders loses its arrow. The second
// pass is the one that can stall -- on macOS, looking inside Desktop or
// Documents waits on a privacy prompt -- and it no longer holds up the first. A dead NFS or SMB mount therefore leaves one
// "Loading..." row, never a frozen window. Results come back through the
// application object and a QPointer, as VolumeMonitor's do, so a listing that
// finishes after the pane is gone goes nowhere.
//
// Expanded folders are watched, and a change merges into the existing rows,
// so a folder created, renamed or deleted anywhere appears in the tree without
// collapsing what was open.
#pragma once

#include <QHash>
#include <QList>
#include <QSet>
#include <QTreeWidget>

#include "anyfile/volumes.h"

class QFileSystemWatcher;
class QTimer;

namespace anyfile {

class NavPane : public QTreeWidget {
    Q_OBJECT
public:
    explicit NavPane(QWidget *parent = nullptr);

    void setVolumes(const QList<VolumeInfo> &volumes);
    void setShowHidden(bool show);

    // Expands the tree down to path and selects it, without emitting
    // navigate(). Called whenever the active pane's folder changes. Folders on
    // the way that are not listed yet are listed first, so this completes
    // asynchronously.
    void revealPath(const QString &path);

    // For the tests.
    QStringList volumeRoots() const;
    QString currentPath() const;
    QTreeWidgetItem *itemForPath(const QString &path) const;
    QStringList childNames(QTreeWidgetItem *item) const;
    bool isIdle() const { return m_inFlight.isEmpty(); }
    // Stalls every look-ahead pass, as a pending macOS privacy prompt does.
    static void setLookAheadDelayForTests(int ms);

signals:
    // Empty means This PC.
    void navigate(const QString &path);
    void dropRequested(const QStringList &paths, const QString &destDir);

protected:
    void keyPressEvent(QKeyEvent *event) override;
    void dragEnterEvent(QDragEnterEvent *event) override;
    void dragMoveEvent(QDragMoveEvent *event) override;
    void dragLeaveEvent(QDragLeaveEvent *event) override;
    void dropEvent(QDropEvent *event) override;

private:
    struct Listing {
        QString path;
        bool ok = false;
        bool complete = false;  // false: names only, subfolders not looked into yet
        QStringList names;
        QList<bool> hasSubfolders;
    };
    static Listing list(const QString &path, bool showHidden);
    static void lookAhead(Listing &l, bool showHidden);

    QTreeWidgetItem *makeFolderItem(const QString &path, const QString &name, bool hasKids);
    void onExpanded(QTreeWidgetItem *item);
    void onCollapsed(QTreeWidgetItem *item);
    void load(QTreeWidgetItem *item);
    void applyListing(const Listing &l);
    void merge(QTreeWidgetItem *item, const Listing &l);
    void continueReveal();
    void syncWatches();
    void reloadAll();
    void onItem(QTreeWidgetItem *item);
    void restoreSelection();
    QString dropDirAt(const QPoint &pos) const;

    QTreeWidgetItem *m_quick = nullptr;
    QTreeWidgetItem *m_pc = nullptr;
    QFileSystemWatcher *m_watcher = nullptr;
    QTimer *m_keyNav = nullptr;      // keyboard moves navigate after a pause
    QTimer *m_hoverExpand = nullptr; // a drag that rests on a folder opens it
    QTreeWidgetItem *m_hoverItem = nullptr;

    bool m_showHidden = false;
    bool m_syncing = false;          // selection changes made by revealPath()
    QString m_revealTarget;
    QString m_followPath;            // the active pane's folder
    QSet<QString> m_inFlight;        // paths being listed
    QSet<QString> m_reloadAgain;     // changed again while being listed
};

}  // namespace anyfile
