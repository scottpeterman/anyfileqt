// app/aboutdialog.h
//
// Help > About AnyFile, and the Licenses window it opens.
//
// What the licences ask of an interactive program, shown where a user looks:
//   - GPL v3 section 0 ("Appropriate Legal Notices"): a copyright notice, that
//     there is no warranty, that the program may be redistributed under the
//     GPL, and how to read the GPL.
//   - LGPL v3 for Qt: that Qt is used under it, where its source is, and that
//     the Qt libraries can be replaced. Qt's logo is the one Qt itself ships
//     inside QtWidgets for its own About Qt box, so no copy of the trademark is
//     kept in this repository.
//   - The BSD-style licences of libarchive and its codecs: their texts.
// Every text is compiled in as a resource (:/legal/...), so the Licenses
// window works the same from a build tree as from a package.
#pragma once

#include <QDialog>
#include <QIcon>
#include <QStringList>

class QListWidget;
class QTextBrowser;

namespace anyfile {

// The application's icon from the compiled-in sizes (:/icons/).
QIcon appIcon();

class AboutDialog : public QDialog {
    Q_OBJECT
public:
    explicit AboutDialog(QWidget *parent = nullptr);
    bool hasQtLogo() const { return m_qtLogo; }

private:
    bool m_qtLogo = false;
};

class LicensesDialog : public QDialog {
    Q_OBJECT
public:
    explicit LicensesDialog(QWidget *parent = nullptr);

    // For the tests: each entry's title, and the text it shows.
    QStringList titles() const;
    QString textFor(int row) const;

private:
    void showEntry(int row);

    QListWidget *m_list = nullptr;
    QTextBrowser *m_text = nullptr;
};

}  // namespace anyfile
