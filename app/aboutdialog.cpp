// app/aboutdialog.cpp
#include "app/aboutdialog.h"

#include <QApplication>
#include <QDialogButtonBox>
#include <QFile>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSplitter>
#include <QTextBrowser>
#include <QVBoxLayout>

namespace anyfile {

namespace {

const char *kRepo = "https://github.com/scottpeterman/anyfileqt";

// Title, resource, and whether it is Markdown rather than plain text.
struct Legal {
    const char *title;
    const char *path;
    bool markdown;
};
const Legal kLegal[] = {
    {QT_TRANSLATE_NOOP("anyfile::LicensesDialog", "Third-party notices"), ":/legal/THIRD_PARTY_NOTICES.md", true},
    {QT_TRANSLATE_NOOP("anyfile::LicensesDialog", "AnyFile: GNU GPL v3"), ":/legal/LICENSE", false},
    {QT_TRANSLATE_NOOP("anyfile::LicensesDialog", "Qt: GNU LGPL v3"), ":/legal/licenses/LGPL-3.0.txt", false},
    {QT_TRANSLATE_NOOP("anyfile::LicensesDialog", "libarchive"), ":/legal/licenses/libarchive.txt", false},
    {QT_TRANSLATE_NOOP("anyfile::LicensesDialog", "zlib"), ":/legal/licenses/zlib.txt", false},
    {QT_TRANSLATE_NOOP("anyfile::LicensesDialog", "bzip2"), ":/legal/licenses/bzip2.txt", false},
    {QT_TRANSLATE_NOOP("anyfile::LicensesDialog", "liblzma (XZ Utils)"), ":/legal/licenses/xz-liblzma-0BSD.txt", false},
    {QT_TRANSLATE_NOOP("anyfile::LicensesDialog", "zstd"), ":/legal/licenses/zstd-BSD.txt", false},
};

QString readResource(const char *path) {
    QFile f(QString::fromLatin1(path));
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

QLabel *wrapped(const QString &html, QWidget *parent) {
    auto *l = new QLabel(html, parent);
    l->setWordWrap(true);
    l->setTextFormat(Qt::RichText);
    l->setOpenExternalLinks(true);
    l->setTextInteractionFlags(Qt::TextBrowserInteraction);
    return l;
}

}  // namespace

QIcon appIcon() {
    QIcon icon;
    for (int px : {16, 24, 32, 48, 64, 128, 256, 512})
        icon.addFile(QStringLiteral(":/icons/anyfile-%1.png").arg(px), QSize(px, px));
    return icon;
}

AboutDialog::AboutDialog(QWidget *parent) : QDialog(parent) {
    setWindowTitle(tr("About AnyFile"));
    auto *lay = new QVBoxLayout(this);
    lay->setSpacing(12);

    // --- AnyFile ---------------------------------------------------------------
    auto *head = new QHBoxLayout;
    // From the resources, not QApplication::windowIcon(): on macOS the window
    // icon is left unset so the Dock keeps the bundle's .icns.
    const QIcon icon64 = appIcon();
    if (!icon64.isNull()) {
        auto *icon = new QLabel(this);
        icon->setPixmap(icon64.pixmap(64, 64));
        icon->setAlignment(Qt::AlignTop);
        head->addWidget(icon);
    }
    auto *title = new QLabel(
        tr("<span style='font-size:large'><b>AnyFile</b> %1</span><br>"
           "A Windows-styled file manager for Linux, macOS and Windows.<br>"
           "<a href='%2'>%2</a>")
            .arg(QCoreApplication::applicationVersion(), QString::fromLatin1(kRepo)),
        this);
    title->setOpenExternalLinks(true);
    title->setTextInteractionFlags(Qt::TextBrowserInteraction);
    head->addWidget(title, 1);
    lay->addLayout(head);

    // GPL v3 section 0, "Appropriate Legal Notices".
    lay->addWidget(wrapped(
        tr("Copyright &copy; 2026 Scott Peterman.<br>"
           "AnyFile is free software: you can redistribute it and/or modify it under the "
           "terms of the GNU General Public License, version 3. It comes with "
           "<b>ABSOLUTELY NO WARRANTY</b>. The license is under <i>Licenses</i> below."),
        this));

    // --- Qt --------------------------------------------------------------------
    auto *qtRow = new QHBoxLayout;
    // Qt's own logo, from the resources QtWidgets carries for QMessageBox::
    // aboutQt(). Not a public path: if a Qt version drops it, the row simply
    // has no logo.
    const QPixmap logo(QStringLiteral(":/qt-project.org/qmessagebox/images/qtlogo-64.png"));
    if (!logo.isNull()) {
        auto *l = new QLabel(this);
        l->setPixmap(logo);
        l->setAlignment(Qt::AlignTop);
        l->setToolTip(tr("Built with Qt"));
        qtRow->addWidget(l);
        m_qtLogo = true;
    }
    const QString running = QString::fromLatin1(qVersion());
    const QString built = QStringLiteral(QT_VERSION_STR);
    const QString version = running == built ? tr("Qt %1").arg(running)
                                             : tr("Qt %1 (built with %2)").arg(running, built);
    qtRow->addWidget(
        wrapped(tr("<b>Built with %1</b>, used under the GNU Lesser General Public License "
                   "v3. Qt is linked dynamically: the Qt libraries shipped with AnyFile are "
                   "unmodified, and you may replace them with your own build of a compatible "
                   "version. Qt's source code is available from "
                   "<a href='https://download.qt.io/official_releases/qt/'>download.qt.io</a>.<br>"
                   "Qt and the Qt logo are trademarks of The Qt Company Ltd.")
                    .arg(version),
                this),
        1);
    lay->addLayout(qtRow);

    lay->addWidget(wrapped(
        tr("Compress and extract use libarchive, zlib, bzip2, liblzma and zstd, each under "
           "its own permissive license."),
        this));

    // --- buttons ---------------------------------------------------------------
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    QPushButton *licenses = buttons->addButton(tr("Licenses..."), QDialogButtonBox::ActionRole);
    QPushButton *aboutQt = buttons->addButton(tr("About Qt"), QDialogButtonBox::ActionRole);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(licenses, &QPushButton::clicked, this, [this] { LicensesDialog(this).exec(); });
    connect(aboutQt, &QPushButton::clicked, this, [this] { QMessageBox::aboutQt(this); });
    lay->addWidget(buttons);

    setMinimumWidth(520);
    setMaximumWidth(640);
}

LicensesDialog::LicensesDialog(QWidget *parent) : QDialog(parent) {
    setWindowTitle(tr("Licenses"));
    auto *lay = new QVBoxLayout(this);
    auto *split = new QSplitter(this);
    m_list = new QListWidget(split);
    m_text = new QTextBrowser(split);
    m_text->setOpenExternalLinks(true);
    split->setStretchFactor(1, 1);
    split->setSizes({200, 640});
    for (const Legal &l : kLegal) m_list->addItem(tr(l.title));
    m_list->setMaximumWidth(220);
    lay->addWidget(split, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    lay->addWidget(buttons);

    connect(m_list, &QListWidget::currentRowChanged, this, &LicensesDialog::showEntry);
    m_list->setCurrentRow(0);
    resize(860, 600);
}

void LicensesDialog::showEntry(int row) {
    if (row < 0 || row >= int(std::size(kLegal))) return;
    const Legal &l = kLegal[row];
    const QString text = readResource(l.path);
    if (l.markdown) {
        m_text->document()->setDefaultFont(font());
        m_text->setMarkdown(text);
    } else {
        m_text->document()->setDefaultFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
        m_text->setPlainText(text);
    }
    m_text->moveCursor(QTextCursor::Start);
}

QStringList LicensesDialog::titles() const {
    QStringList out;
    for (int i = 0; i < m_list->count(); ++i) out << m_list->item(i)->text();
    return out;
}

QString LicensesDialog::textFor(int row) const {
    return row >= 0 && row < int(std::size(kLegal)) ? readResource(kLegal[row].path) : QString();
}

}  // namespace anyfile
