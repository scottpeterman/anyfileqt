// app/navpane.cpp
#include "app/navpane.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QDragEnterEvent>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QHeaderView>
#include <QKeyEvent>
#include <QMimeData>
#include <QPointer>
#include <QSet>
#include <QStandardPaths>
#include <QTimer>
#include <QTreeWidgetItemIterator>
#include <QUrl>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>

#include "anyfile/fsinfo.h"
#include "anyfile/naming.h"

namespace anyfile {

namespace {

constexpr int kPathRole = Qt::UserRole + 1;
constexpr int kNavigableRole = Qt::UserRole + 2;
constexpr int kFolderRole = Qt::UserRole + 3;       // expands into subfolders
constexpr int kStateRole = Qt::UserRole + 4;        // State below
constexpr int kPlaceholderRole = Qt::UserRole + 5;  // the row under an unlisted folder
constexpr int kReadableRole = Qt::UserRole + 6;     // its last listing succeeded

enum State { Unlisted = 0, Loading = 1, Listed = 2 };

std::atomic<int> g_lookAheadDelayMs{0};

constexpr Qt::CaseSensitivity kCase =
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
    Qt::CaseInsensitive;
#else
    Qt::CaseSensitive;
#endif

QString clean(const QString &p) {
    return p.isEmpty() ? p : QDir::cleanPath(QDir::fromNativeSeparators(p));
}

bool samePath(const QString &a, const QString &b) { return a.compare(b, kCase) == 0; }

// path is root itself or somewhere below it. Roots may end in a separator
// ("/", "C:/") or not ("/Users/me").
bool under(const QString &path, const QString &root) {
    if (root.isEmpty()) return false;
    if (samePath(path, root)) return true;
    const QString r = root.endsWith(QLatin1Char('/')) ? root : root + QLatin1Char('/');
    return path.startsWith(r, kCase);
}

bool isNetworkFs(const QString &fs) {
    static const QSet<QString> net = {"nfs", "nfs4", "cifs", "smbfs", "smb3", "afpfs",
                                      "webdav", "davfs", "fuse.sshfs", "fuse.gvfsd-fuse",
                                      "9p"};
    return net.contains(fs.toLower());
}

QString pathOf(const QTreeWidgetItem *i) { return i ? i->data(0, kPathRole).toString() : QString(); }
bool isFolder(const QTreeWidgetItem *i) { return i && i->data(0, kFolderRole).toBool(); }
int stateOf(const QTreeWidgetItem *i) { return i->data(0, kStateRole).toInt(); }
bool isPlaceholder(const QTreeWidgetItem *i) { return i->data(0, kPlaceholderRole).toBool(); }

QTreeWidgetItem *placeholderOf(QTreeWidgetItem *item) {
    for (int i = 0; i < item->childCount(); ++i)
        if (isPlaceholder(item->child(i))) return item->child(i);
    return nullptr;
}

void addPlaceholder(QTreeWidgetItem *item) {
    if (placeholderOf(item)) return;
    auto *ph = new QTreeWidgetItem(item);
    ph->setData(0, kPlaceholderRole, true);
    ph->setFlags(Qt::NoItemFlags);
}

}  // namespace

NavPane::NavPane(QWidget *parent) : QTreeWidget(parent) {
    setHeaderHidden(true);
    setRootIsDecorated(true);
    setIndentation(14);
    setUniformRowHeights(true);
    setExpandsOnDoubleClick(false);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setFocusPolicy(Qt::ClickFocus);
    setMinimumWidth(150);
    // A long path scrolls sideways rather than eliding every name in it.
    header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    header()->setStretchLastSection(false);
    setAcceptDrops(true);
    setDragDropMode(QAbstractItemView::DropOnly);

    m_watcher = new QFileSystemWatcher(this);
    connect(m_watcher, &QFileSystemWatcher::directoryChanged, this, [this](const QString &p) {
        if (m_inFlight.contains(p)) {
            m_reloadAgain.insert(p);
            return;
        }
        if (QTreeWidgetItem *it = itemForPath(p)) load(it);
    });

    m_keyNav = new QTimer(this);
    m_keyNav->setSingleShot(true);
    m_keyNav->setInterval(300);
    connect(m_keyNav, &QTimer::timeout, this, [this] { onItem(currentItem()); });

    m_hoverExpand = new QTimer(this);
    m_hoverExpand->setSingleShot(true);
    m_hoverExpand->setInterval(700);
    connect(m_hoverExpand, &QTimer::timeout, this, [this] {
        if (m_hoverItem && isFolder(m_hoverItem) && m_hoverItem->childCount() > 0)
            m_hoverItem->setExpanded(true);
    });

    QFileIconProvider icons;
    const QFont bold = [this] {
        QFont f = font();
        f.setBold(true);
        return f;
    }();

    m_quick = new QTreeWidgetItem(this, {tr("Quick access")});
    m_quick->setFont(0, bold);
    m_quick->setFlags(Qt::ItemIsEnabled);

    // In Explorer's order, each one only if it exists. On Linux several of
    // these resolve to $HOME when the XDG user-dirs are not set, and listing
    // Home five times is worse than listing it once.
    const QList<QPair<QString, QStandardPaths::StandardLocation>> places = {
        {tr("Home"), QStandardPaths::HomeLocation},
        {tr("Desktop"), QStandardPaths::DesktopLocation},
        {tr("Documents"), QStandardPaths::DocumentsLocation},
        {tr("Downloads"), QStandardPaths::DownloadLocation},
        {tr("Pictures"), QStandardPaths::PicturesLocation},
        {tr("Music"), QStandardPaths::MusicLocation},
        {tr("Videos"), QStandardPaths::MoviesLocation},
    };
    QSet<QString> seen;
    for (const auto &p : places) {
        const QString path = clean(QStandardPaths::writableLocation(p.second));
        if (path.isEmpty() || seen.contains(path) || !QFileInfo(path).isDir()) continue;
        seen.insert(path);
        m_quick->addChild(makeFolderItem(path, p.first, true));
    }

#ifdef Q_OS_WIN
    m_pc = new QTreeWidgetItem(this, {tr("This PC")});
    m_pc->setData(0, kPathRole, QString());
    m_pc->setData(0, kNavigableRole, true);
    m_pc->setIcon(0, icons.icon(QFileIconProvider::Computer));
#else
    m_pc = new QTreeWidgetItem(this, {tr("Locations")});
    m_pc->setFlags(Qt::ItemIsEnabled);
#endif
    m_pc->setFont(0, bold);

    m_quick->setExpanded(true);
    m_pc->setExpanded(true);

    connect(this, &QTreeWidget::itemExpanded, this, &NavPane::onExpanded);
    connect(this, &QTreeWidget::itemCollapsed, this, &NavPane::onCollapsed);
    connect(this, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *i) {
        m_keyNav->stop();
        onItem(i);
    });
    connect(this, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *i) {
        m_keyNav->stop();
        onItem(i);
    });
}

QTreeWidgetItem *NavPane::makeFolderItem(const QString &path, const QString &name, bool hasKids) {
    static const QIcon folder = QFileIconProvider().icon(QFileIconProvider::Folder);
    auto *it = new QTreeWidgetItem({name});
    it->setIcon(0, folder);
    it->setData(0, kPathRole, path);
    it->setData(0, kNavigableRole, true);
    it->setData(0, kFolderRole, true);
    it->setData(0, kStateRole, Unlisted);
    it->setToolTip(0, QDir::toNativeSeparators(path));
    if (hasKids) addPlaceholder(it);
    return it;
}

// --- listing ------------------------------------------------------------------

NavPane::Listing NavPane::list(const QString &path, bool showHidden) {
    // Runs on a worker thread: QDir and QFileInfo only, no widgets.
    Listing l;
    l.path = path;
    const QDir dir(path);
    if (!dir.exists() || !QFileInfo(path).isReadable()) return l;
    l.ok = true;

    QDir::Filters f = QDir::Dirs | QDir::NoDotAndDotDot;
    if (showHidden) f |= QDir::Hidden;
    QFileInfoList kids = dir.entryInfoList(f, QDir::NoSort);
#ifdef Q_OS_MACOS
    // Finder shows an .app or any other bundle as a file, and so does this
    // tree. The pane still opens into one if asked.
    kids.erase(std::remove_if(kids.begin(), kids.end(),
                              [](const QFileInfo &fi) { return fi.isBundle(); }),
               kids.end());
#endif
    std::sort(kids.begin(), kids.end(), [](const QFileInfo &a, const QFileInfo &b) {
        return naturalCompare(a.fileName(), b.fileName()) < 0;
    });
    for (const QFileInfo &k : kids) {
        l.names.append(k.fileName());
        l.hasSubfolders.append(true);  // until lookAhead() says otherwise
    }
    return l;
}

void NavPane::setLookAheadDelayForTests(int ms) { g_lookAheadDelayMs = ms; }

void NavPane::lookAhead(Listing &l, bool showHidden) {
    if (const int ms = g_lookAheadDelayMs.load())
        std::this_thread::sleep_for(std::chrono::milliseconds(ms));
    QDir::Filters f = QDir::Dirs | QDir::NoDotAndDotDot;
    if (showHidden) f |= QDir::Hidden;
    const QString base = l.path.endsWith(QLatin1Char('/')) ? l.path : l.path + QLatin1Char('/');
    for (int i = 0; i < l.names.size(); ++i) {
        // Does it have any subfolder at all? Stops at the first one, so a
        // folder of a million files costs one entry.
        QDirIterator it(base + l.names.at(i), f);
        l.hasSubfolders[i] = it.hasNext();
    }
    l.complete = true;
}

void NavPane::load(QTreeWidgetItem *item) {
    if (!isFolder(item)) return;
    const QString path = pathOf(item);
    item->setData(0, kStateRole, Loading);
    if (QTreeWidgetItem *ph = placeholderOf(item)) ph->setText(0, tr("Loading..."));
    if (m_inFlight.contains(path)) return;  // already on its way; applies to this row too
    m_inFlight.insert(path);

    QPointer<NavPane> self(this);
    const bool hidden = m_showHidden;
    // A detached thread, as VolumeMonitor does it: a listing stuck on a dead
    // network mount is abandoned when the process exits rather than waited
    // for. Delivered through the application object; the QPointer is checked
    // on the UI thread.
    std::thread([self, path, hidden] {
        Listing l = list(path, hidden);
        const auto post = [self](const Listing &copy) {
            QCoreApplication *app = QCoreApplication::instance();
            if (!app) return;
            QMetaObject::invokeMethod(
                app,
                [self, copy] {
                    if (self) self->applyListing(copy);
                },
                Qt::QueuedConnection);
        };
        if (!l.ok || l.names.isEmpty()) {
            l.complete = true;
            post(l);
            return;
        }
        post(l);  // the names, now
        lookAhead(l, hidden);
        post(l);  // and the arrows
    }).detach();
}

void NavPane::applyListing(const Listing &l) {
    if (l.complete) m_inFlight.remove(l.path);
    // Every row showing this folder: Home under Quick access and the same
    // folder under its volume are two rows for one listing.
    QList<QTreeWidgetItem *> rows;
    for (QTreeWidgetItemIterator it(this); *it; ++it)
        if (isFolder(*it) && pathOf(*it) == l.path && stateOf(*it) != Unlisted) rows.append(*it);
    for (QTreeWidgetItem *r : rows) {
        merge(r, l);
        r->setData(0, kStateRole, Listed);
        r->setData(0, kReadableRole, l.ok);
    }
    if (l.complete && m_reloadAgain.remove(l.path) && !rows.isEmpty()) load(rows.first());
    syncWatches();
    continueReveal();
}

void NavPane::merge(QTreeWidgetItem *item, const Listing &l) {
    delete placeholderOf(item);

    QHash<QString, QTreeWidgetItem *> have;
    for (int i = 0; i < item->childCount(); ++i)
        have.insert(item->child(i)->text(0), item->child(i));

    // Gone first, so what remains is already in the new order.
    const QSet<QString> want(l.names.cbegin(), l.names.cend());
    for (auto it = have.begin(); it != have.end();) {
        if (!want.contains(it.key())) {
            if (it.value() == m_hoverItem) m_hoverItem = nullptr;
            delete it.value();
            it = have.erase(it);
        } else {
            ++it;
        }
    }

    const QString base = l.path.endsWith(QLatin1Char('/')) ? l.path : l.path + QLatin1Char('/');
    for (int i = 0; i < l.names.size(); ++i) {
        const QString &name = l.names.at(i);
        const bool kids = l.hasSubfolders.at(i);
        QTreeWidgetItem *row = have.value(name);
        if (!row) {
            item->insertChild(i, makeFolderItem(base + name, name, kids));
            continue;
        }
        if (item->indexOfChild(row) != i) {
            // Not expected -- the sort is stable -- but a wrong order is worse
            // than a lost expansion.
            item->takeChild(item->indexOfChild(row));
            item->insertChild(i, row);
        }
        // A folder not listed yet only knows whether to show an arrow, and
        // only once the look-ahead has run.
        if (l.complete && stateOf(row) == Unlisted) {
            if (kids)
                addPlaceholder(row);
            else
                delete placeholderOf(row);
        }
    }
}

void NavPane::onExpanded(QTreeWidgetItem *item) {
    // setVolumes() putting back the expansion that taking rows out of the
    // tree forgot: nothing changed on disk, and syncWatches() runs after.
    if (!isFolder(item) || (m_syncing && stateOf(item) == Listed)) return;
    // A folder listed earlier and collapsed since was not watched meanwhile;
    // listing it again brings it up to date without collapsing anything.
    if (stateOf(item) == Unlisted ||
        (stateOf(item) == Listed && !m_watcher->directories().contains(pathOf(item))))
        load(item);
    else
        syncWatches();
}

void NavPane::onCollapsed(QTreeWidgetItem *) {
    if (!m_syncing) syncWatches();  // see onExpanded()
}

void NavPane::syncWatches() {
    QSet<QString> want;
    for (QTreeWidgetItemIterator it(this); *it; ++it)
        if (isFolder(*it) && (*it)->isExpanded() && stateOf(*it) == Listed &&
            (*it)->data(0, kReadableRole).toBool())
            want.insert(pathOf(*it));
    const QStringList now = m_watcher->directories();
    QStringList drop;
    for (const QString &p : now)
        if (!want.remove(p)) drop.append(p);
    if (!drop.isEmpty()) m_watcher->removePaths(drop);
    if (!want.isEmpty()) m_watcher->addPaths(QStringList(want.cbegin(), want.cend()));
}

void NavPane::reloadAll() {
    QList<QTreeWidgetItem *> open;
    for (QTreeWidgetItemIterator it(this); *it; ++it) {
        QTreeWidgetItem *i = *it;
        if (!isFolder(i) || stateOf(i) == Unlisted) continue;
        if (i->isExpanded()) {
            open.append(i);
        } else {
            // Forgotten rather than listed: it is listed again when opened.
            qDeleteAll(i->takeChildren());
            i->setData(0, kStateRole, Unlisted);
            addPlaceholder(i);
        }
    }
    for (QTreeWidgetItem *i : open) load(i);
}

void NavPane::setShowHidden(bool show) {
    if (show == m_showHidden) return;
    m_showHidden = show;
    reloadAll();
}

// --- following the pane -------------------------------------------------------

void NavPane::restoreSelection() {
    m_syncing = true;
    setCurrentItem(nullptr);
    m_syncing = false;
    revealPath(m_followPath);
}

void NavPane::revealPath(const QString &path) {
    const QString target = clean(path);
    m_followPath = target;
#ifdef Q_OS_WIN
    if (target.isEmpty()) {
        m_syncing = true;
        setCurrentItem(m_pc);
        m_syncing = false;
        m_revealTarget.clear();
        return;
    }
#endif
    // Already on it -- typically because the click that navigated here was in
    // the tree. Moving the selection to another branch that also contains
    // this folder would yank it out from under the mouse.
    if (currentItem() && isFolder(currentItem()) && samePath(pathOf(currentItem()), target)) {
        m_revealTarget.clear();
        return;
    }
    m_revealTarget = target;
    continueReveal();
}

void NavPane::continueReveal() {
    if (m_revealTarget.isEmpty()) return;
    const QString target = m_revealTarget;

    // The closest root that contains the folder: Home over the system volume
    // for anything under the home folder, which is where most navigating
    // happens.
    QTreeWidgetItem *item = nullptr;
    for (QTreeWidgetItem *group : {m_quick, m_pc}) {
        for (int i = 0; i < group->childCount(); ++i) {
            QTreeWidgetItem *c = group->child(i);
            if (isFolder(c) && under(target, pathOf(c)) &&
                (!item || pathOf(c).size() > pathOf(item).size()))
                item = c;
        }
    }
    const auto select = [this](QTreeWidgetItem *i) {
        m_syncing = true;
        setCurrentItem(i);
        if (i) scrollToItem(i);
        m_syncing = false;
    };
    if (!item) {
        m_revealTarget.clear();
        select(nullptr);
        return;
    }

    for (;;) {
        if (samePath(pathOf(item), target)) {
            m_revealTarget.clear();
            select(item);
            return;
        }
        if (stateOf(item) != Listed) {
            // Listed first; applyListing() calls back in here.
            if (!item->isExpanded())
                item->setExpanded(true);
            else if (stateOf(item) == Unlisted)
                load(item);
            return;
        }
        QTreeWidgetItem *next = nullptr;
        for (int i = 0; i < item->childCount(); ++i)
            if (under(target, pathOf(item->child(i)))) next = item->child(i);
        if (!next) {
            // Not in the tree: a hidden folder with hidden items off, or one
            // that went away. The deepest folder reached stands in for it.
            m_revealTarget.clear();
            select(item);
            return;
        }
        item->setExpanded(true);
        item = next;
    }
}

// --- volumes ------------------------------------------------------------------

void NavPane::setVolumes(const QList<VolumeInfo> &volumes) {
    // Diffed, not rebuilt: a volume's rows may be open several levels deep,
    // and a USB stick arriving should not collapse them.
    QHash<QString, QTreeWidgetItem *> old;
    QSet<QTreeWidgetItem *> expanded;
    for (int i = 0; i < m_pc->childCount(); ++i)
        old.insert(pathOf(m_pc->child(i)), m_pc->child(i));
    for (QTreeWidgetItemIterator it(m_pc); *it; ++it) {
        if ((*it)->isExpanded() && (*it) != m_pc) expanded.insert(*it);
        // The iterator walks past the end of m_pc into later top-level items.
        if ((*it)->parent() == nullptr && *it != m_pc) break;
    }
    const QString current = currentItem() ? pathOf(currentItem()) : QString();
    const bool currentUnderPc = currentItem() && currentItem() != m_pc &&
                                [this] {
                                    for (QTreeWidgetItem *p = currentItem(); p; p = p->parent())
                                        if (p == m_pc) return true;
                                    return false;
                                }();

    m_syncing = true;
    const QList<QTreeWidgetItem *> taken = m_pc->takeChildren();
    Q_UNUSED(taken);
    QFileIconProvider icons;
    for (const VolumeInfo &v : volumes) {
        const QString root = clean(v.root);
        QTreeWidgetItem *it = old.take(root);
        if (!it) it = makeFolderItem(root, v.name, true);
        it->setText(0, v.name);
        it->setIcon(0, icons.icon(isNetworkFs(v.fsType) ? QFileIconProvider::Network
                                                        : QFileIconProvider::Drive));
        it->setToolTip(0, tr("%1\n%2 free of %3  (%4)")
                              .arg(QDir::toNativeSeparators(v.root), humanSize(v.bytesFree),
                                   humanSize(v.bytesTotal), v.fsType));
        m_pc->addChild(it);
    }
    for (QTreeWidgetItem *gone : std::as_const(old)) {
        if (m_hoverItem) {
            for (QTreeWidgetItem *p = m_hoverItem; p; p = p->parent())
                if (p == gone) m_hoverItem = nullptr;
        }
        delete gone;
    }
    m_pc->setExpanded(true);
    // Taking rows out of the tree forgets their expansion; put it back.
    for (QTreeWidgetItemIterator it(m_pc); *it; ++it) {
        if ((*it)->parent() == nullptr && *it != m_pc) break;
        if (expanded.contains(*it)) (*it)->setExpanded(true);
    }
    m_syncing = false;

    if (currentUnderPc && !current.isEmpty()) {
        setCurrentItem(nullptr);
        revealPath(current);
    }
    syncWatches();
}

QStringList NavPane::volumeRoots() const {
    QStringList out;
    for (int i = 0; i < m_pc->childCount(); ++i) out.append(pathOf(m_pc->child(i)));
    return out;
}

QString NavPane::currentPath() const {
    return currentItem() ? pathOf(currentItem()) : QString();
}

QTreeWidgetItem *NavPane::itemForPath(const QString &path) const {
    const QString p = clean(path);
    for (QTreeWidgetItemIterator it(const_cast<NavPane *>(this)); *it; ++it)
        if (isFolder(*it) && pathOf(*it) == p) return *it;
    return nullptr;
}

QStringList NavPane::childNames(QTreeWidgetItem *item) const {
    QStringList out;
    if (!item) return out;
    for (int i = 0; i < item->childCount(); ++i)
        if (!isPlaceholder(item->child(i))) out.append(item->child(i)->text(0));
    return out;
}

// --- navigating from the tree -------------------------------------------------

void NavPane::onItem(QTreeWidgetItem *item) {
    if (!item || !item->data(0, kNavigableRole).toBool()) return;
    // Only open folders are watched, so a folder that gained or lost its
    // subfolders while closed shows the wrong arrow until it is listed again.
    // Clicking it is the moment that matters.
    if (isFolder(item) && stateOf(item) != Loading && !item->isExpanded()) load(item);
    emit navigate(item->data(0, kPathRole).toString());
}

void NavPane::keyPressEvent(QKeyEvent *event) {
    QTreeWidgetItem *before = currentItem();
    QTreeWidget::keyPressEvent(event);
    // Explorer follows the arrow keys after a short pause, so holding Down
    // through a long list does not load every folder on the way.
    if (currentItem() != before && !m_syncing) m_keyNav->start();
}

// --- dropping onto a folder ---------------------------------------------------

QString NavPane::dropDirAt(const QPoint &pos) const {
    const QTreeWidgetItem *it = itemAt(pos);
    return isFolder(it) ? pathOf(it) : QString();
}

void NavPane::dragEnterEvent(QDragEnterEvent *event) {
    if (event->mimeData()->hasUrls())
        event->acceptProposedAction();
    else
        event->ignore();
}

void NavPane::dragMoveEvent(QDragMoveEvent *event) {
    const QPoint pos = event->position().toPoint();
    QTreeWidgetItem *it = itemAt(pos);
    if (it != m_hoverItem) {
        m_hoverItem = it;
        m_hoverExpand->start();
    }
    if (dropDirAt(pos).isEmpty()) {
        event->ignore();
        return;
    }
    // The target row is highlighted the way a selection is; the selection
    // that tracks the pane is put back when the drag ends.
    m_syncing = true;
    setCurrentItem(it);
    m_syncing = false;
    event->acceptProposedAction();
}

void NavPane::dragLeaveEvent(QDragLeaveEvent *event) {
    m_hoverExpand->stop();
    m_hoverItem = nullptr;
    QTreeWidget::dragLeaveEvent(event);
    restoreSelection();
}

void NavPane::dropEvent(QDropEvent *event) {
    m_hoverExpand->stop();
    m_hoverItem = nullptr;
    const QString dir = dropDirAt(event->position().toPoint());
    QStringList paths;
    for (const QUrl &u : event->mimeData()->urls())
        if (u.isLocalFile()) paths.append(u.toLocalFile());
    restoreSelection();
    if (dir.isEmpty() || paths.isEmpty()) {
        event->ignore();
        return;
    }
    // Copy, as the panes' views report it: the job decides copy or move from
    // the modifier keys, and telling another application "moved" would have
    // it delete its originals on top of that.
    event->setDropAction(Qt::CopyAction);
    event->accept();
    emit dropRequested(paths, dir);
}

}  // namespace anyfile
