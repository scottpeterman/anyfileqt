// app/openwithdialog.h
//
// "Choose another app": every application registered for the file, the
// default first and marked, a Browse... for one that is not registered, and
// "Always use this app" where the platform lets AnyFile change the default.
// On Windows the shell's own dialog is used instead (platform/openwith.h).
#pragma once

#include <QDialog>
#include <QList>
#include <QStringList>

#include "app/platform/openwith.h"

class QCheckBox;
class QListWidget;
class QPushButton;

namespace anyfile {

class OpenWithDialog : public QDialog {
    Q_OBJECT
public:
    OpenWithDialog(const QStringList &paths, QWidget *parent = nullptr);

    platform::AppInfo chosen() const;
    bool alwaysUse() const;

    // For the tests.
    QListWidget *list() const { return m_list; }
    QCheckBox *alwaysBox() const { return m_always; }

private:
    void add(const platform::AppInfo &app, bool select);
    void browse();

    QStringList m_paths;
    QList<platform::AppInfo> m_apps;
    QListWidget *m_list = nullptr;
    QCheckBox *m_always = nullptr;
    QPushButton *m_ok = nullptr;
};

}  // namespace anyfile
