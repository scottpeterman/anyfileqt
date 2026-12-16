// app/platform/openwith_win.cpp -- Open with through the Windows shell.
//
// NOT VERIFIED ON WINDOWS: written against the documented shell API; CI
// compiles it.
//
// SHAssocEnumHandlers is what Explorer's own Open with submenu lists, and
// IAssocHandler::Invoke is how it launches one. Changing a default is not
// done here: since Windows 8 an application may not set it, and the shell's
// own dialog (SHOpenWithDialog, with its "Always use this app" box) is the
// only way, so "Choose another app" shows that.
#include "app/platform/openwith.h"

#include <QDir>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QWidget>

#include <algorithm>
#include <functional>
#include <string>

#include "anyfile/naming.h"

#include <windows.h>
#include <objbase.h>
#include <shellapi.h>  // ShellExecuteW; WIN32_LEAN_AND_MEAN leaves it out
#include <shlobj.h>
#include <shobjidl.h>
#include <shlwapi.h>

namespace anyfile::platform {

namespace {

std::wstring wide(const QString &s) { return s.toStdWString(); }

QString takeString(LPWSTR p) {
    if (!p) return {};
    const QString s = QString::fromWCharArray(p);
    CoTaskMemFree(p);
    return s;
}

// COM on this thread for the length of one call. Qt's Windows platform has
// usually initialised it already (OLE, for drag and drop); then this is
// S_FALSE and balanced, or RPC_E_CHANGED_MODE and left alone.
struct ComScope {
    HRESULT hr;
    ComScope() : hr(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)) {}
    ~ComScope() {
        if (SUCCEEDED(hr)) CoUninitialize();
    }
};

QString extensionOf(const QString &path) {
    const QString suffix = QFileInfo(path).suffix();
    return suffix.isEmpty() ? QString() : QLatin1Char('.') + suffix;
}

// Calls fn for each recommended handler of ext; stops when fn returns true.
void eachHandler(const QString &ext, const std::function<bool(IAssocHandler *)> &fn) {
    IEnumAssocHandlers *e = nullptr;
    if (FAILED(SHAssocEnumHandlers(wide(ext).c_str(), ASSOC_FILTER_RECOMMENDED, &e)) || !e) return;
    IAssocHandler *h = nullptr;
    ULONG got = 0;
    while (e->Next(1, &h, &got) == S_OK && got == 1) {
        const bool stop = fn(h);
        h->Release();
        if (stop) break;
    }
    e->Release();
}

QString defaultExecutable(const QString &ext) {
    wchar_t buf[MAX_PATH * 2];
    DWORD len = DWORD(sizeof buf / sizeof buf[0]);
    if (FAILED(AssocQueryStringW(ASSOCF_INIT_IGNOREUNKNOWN, ASSOCSTR_EXECUTABLE,
                                 wide(ext).c_str(), L"open", buf, &len)))
        return {};
    return QString::fromWCharArray(buf);
}

bool sameExe(const QString &a, const QString &b) {
    return QDir::cleanPath(QDir::fromNativeSeparators(a))
               .compare(QDir::cleanPath(QDir::fromNativeSeparators(b)), Qt::CaseInsensitive) == 0;
}

}  // namespace

QList<AppInfo> appsForFiles(const QStringList &paths) {
    QList<AppInfo> out;
    if (paths.isEmpty() || QFileInfo(paths.first()).isDir()) return out;
    const QString ext = extensionOf(paths.first());
    if (ext.isEmpty()) return out;  // the shell's dialog still handles these

    ComScope com;
    const QString def = defaultExecutable(ext);
    QList<AppInfo> rest;
    eachHandler(ext, [&](IAssocHandler *h) {
        LPWSTR name = nullptr, ui = nullptr;
        h->GetName(&name);
        h->GetUIName(&ui);
        AppInfo a{takeString(name), takeString(ui), false};
        if (a.id.isEmpty()) return false;
        if (a.name.isEmpty()) a.name = QFileInfo(a.id).completeBaseName();
        a.isDefault = !def.isEmpty() && sameExe(a.id, def);
        (a.isDefault ? out : rest) << a;
        return false;
    });
    std::sort(rest.begin(), rest.end(), [](const AppInfo &a, const AppInfo &b) {
        return naturalCompare(a.name, b.name) < 0;
    });
    out << rest;
    return out;
}

QIcon appIcon(const AppInfo &app) {
    // GetName is the executable's path for desktop applications; the icon
    // provider reads the icon out of it. Store apps give something that is
    // not a path, and get the generic icon.
    const QFileInfo fi(app.id);
    return fi.exists() ? QFileIconProvider().icon(fi) : QIcon();
}

bool openWith(const QStringList &paths, const AppInfo &app, QString *error) {
    if (paths.isEmpty()) return false;
    ComScope com;
    bool ok = true;
    for (const QString &p : paths) {
        const QString native = QDir::toNativeSeparators(QFileInfo(p).absoluteFilePath());
        bool launched = false;
        // A handler picked with Browse... is not registered for the type;
        // run it directly with the file as its argument.
        if (QFileInfo(app.id).isExecutable() && !app.isDefault) {
            const QString ext = extensionOf(p);
            bool registered = false;
            eachHandler(ext, [&](IAssocHandler *h) {
                LPWSTR name = nullptr;
                h->GetName(&name);
                registered = sameExe(takeString(name), app.id);
                return registered;
            });
            if (!registered) {
                const std::wstring exe = wide(QDir::toNativeSeparators(app.id));
                const std::wstring arg = wide(QLatin1Char('"') + native + QLatin1Char('"'));
                launched = reinterpret_cast<INT_PTR>(ShellExecuteW(
                               nullptr, L"open", exe.c_str(), arg.c_str(), nullptr, SW_SHOWNORMAL)) > 32;
                ok = ok && launched;
                continue;
            }
        }
        IShellItem *item = nullptr;
        if (SUCCEEDED(SHCreateItemFromParsingName(wide(native).c_str(), nullptr, IID_PPV_ARGS(&item)))) {
            IDataObject *data = nullptr;
            if (SUCCEEDED(item->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(&data)))) {
                eachHandler(extensionOf(p), [&](IAssocHandler *h) {
                    LPWSTR name = nullptr;
                    h->GetName(&name);
                    if (!sameExe(takeString(name), app.id)) return false;
                    launched = SUCCEEDED(h->Invoke(data));
                    return true;
                });
                data->Release();
            }
            item->Release();
        }
        ok = ok && launched;
    }
    if (!ok && error) *error = QStringLiteral("%1 could not be started.").arg(app.name);
    return ok;
}

bool canSetDefault() { return false; }

bool setDefaultApp(const QString &, const AppInfo &, QString *error) {
    if (error) *error = QStringLiteral("Windows sets defaults only through its own dialog.");
    return false;
}

bool showNativeChooser(QWidget *parent, const QString &file) {
    ComScope com;
    const std::wstring f = wide(QDir::toNativeSeparators(QFileInfo(file).absoluteFilePath()));
    OPENASINFO info = {};
    info.pcszFile = f.c_str();
    info.pcszClass = nullptr;
    // The shell's dialog with its "Always use this app" box, opening the file
    // with whatever is chosen.
    info.oaifInFlags = OAIF_ALLOW_REGISTRATION | OAIF_REGISTER_EXT | OAIF_EXEC;
    HWND owner = parent ? reinterpret_cast<HWND>(parent->window()->winId()) : nullptr;
    const HRESULT hr = SHOpenWithDialog(owner, &info);
    return SUCCEEDED(hr) || hr == HRESULT_FROM_WIN32(ERROR_CANCELLED);
}

AppInfo appFromPath(const QString &path) {
    return AppInfo{QFileInfo(path).absoluteFilePath(), QFileInfo(path).completeBaseName(), false};
}

}  // namespace anyfile::platform
