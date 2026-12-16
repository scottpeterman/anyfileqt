// app/openwithdialog.cpp
#include "app/openwithdialog.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QStandardPaths>
#include <QVBoxLayout>

#include "app/filetypes.h"

namespace anyfile {

OpenWithDialog::OpenWithDialog(const QStringList &paths, QWidget *parent)
    : QDialog(parent), m_paths(paths) {
    setWindowTitle(tr("Open with"));
    const QFileInfo first(paths.value(0));

    auto *lay = new QVBoxLayout(this);
    auto *title = new QLabel(
        paths.size() == 1 ? tr("How do you want to open \"%1\"?").arg(first.fileName())
                          : tr("How do you want to open these %1 files?").arg(paths.size()),
        this);
    title->setWordWrap(true);
    QFont f = title->font();
    f.setPointSizeF(f.pointSizeF() * 1.15);
    title->setFont(f);
    lay->addWidget(title);

    m_list = new QListWidget(this);
    m_list->setIconSize(QSize(24, 24));
    m_list->setMinimumSize(360, 260);
    lay->addWidget(m_list, 1);

    // ".md files" where there is an extension, the readable type name where
    // there is not.
    const QString kind = first.suffix().isEmpty() ? friendlyType(first)
                                                  : QLatin1Char('.') + first.suffix();
    m_always = new QCheckBox(tr("Always use this app to open %1 files").arg(kind), this);
    m_always->setVisible(platform::canSetDefault());
    lay->addWidget(m_always);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    m_ok = buttons->button(QDialogButtonBox::Ok);
    m_ok->setText(tr("Open"));
    QPushButton *browseBtn = buttons->addButton(tr("Browse..."), QDialogButtonBox::ActionRole);
    lay->addWidget(buttons);

    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(browseBtn, &QPushButton::clicked, this, &OpenWithDialog::browse);
    connect(m_list, &QListWidget::itemDoubleClicked, this, &QDialog::accept);
    connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) {
        m_ok->setEnabled(row >= 0);
        // The current default is already the default.
        const bool isDefault = row >= 0 && m_apps.at(row).isDefault;
        m_always->setEnabled(!isDefault);
        if (isDefault) m_always->setChecked(false);
    });

    const QList<platform::AppInfo> apps = platform::appsForFiles(paths);
    for (int i = 0; i < apps.size(); ++i) add(apps.at(i), i == 0);
    m_ok->setEnabled(m_list->currentRow() >= 0);
    if (apps.isEmpty()) {
        auto *none = new QLabel(tr("No application is registered for this kind of file. "
                                   "Use Browse... to pick one."),
                                this);
        none->setWordWrap(true);
        lay->insertWidget(2, none);
    }
}

void OpenWithDialog::add(const platform::AppInfo &app, bool select) {
    m_apps << app;
    auto *it = new QListWidgetItem(platform::appIcon(app),
                                   app.isDefault ? tr("%1 (default)").arg(app.name) : app.name,
                                   m_list);
    it->setToolTip(app.id);
    if (select) m_list->setCurrentItem(it);
}

void OpenWithDialog::browse() {
#ifdef Q_OS_MACOS
    const QString start = QStringLiteral("/Applications");
    const QString filter = tr("Applications (*.app)");
#elif defined(Q_OS_WIN)
    const QString start = qEnvironmentVariable("ProgramFiles");
    const QString filter = tr("Programs (*.exe)");
#else
    const QString start = QStringLiteral("/usr/bin");
    const QString filter;
#endif
    const QString path = QFileDialog::getOpenFileName(this, tr("Choose an application"), start, filter);
    if (path.isEmpty()) return;
    // Already listed: select that row rather than adding a second.
    for (int i = 0; i < m_apps.size(); ++i) {
        if (QFileInfo(m_apps.at(i).id) == QFileInfo(path)) {
            m_list->setCurrentRow(i);
            return;
        }
    }
    add(platform::appFromPath(path), true);
}

platform::AppInfo OpenWithDialog::chosen() const {
    const int row = m_list->currentRow();
    return row >= 0 ? m_apps.at(row) : platform::AppInfo{};
}

bool OpenWithDialog::alwaysUse() const { return m_always->isVisible() && m_always->isEnabled() && m_always->isChecked(); }

}  // namespace anyfile
