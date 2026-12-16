// app/platform/openwith_mac.mm -- Open with through Launch Services.
//
// NOT VERIFIED IN THE SANDBOX: there is no macOS SDK there. Written against
// the documented NSWorkspace API; CI compiles it, the Mac runs it.
//
// The deployment target is 11.0, so the macOS 12 calls are behind
// @available with the older Launch Services call as the fallback.
// Compiled without ARC, as Qt's own .mm files are: everything here is
// autoreleased inside an @autoreleasepool.
#include "app/platform/openwith.h"

#include <QFileIconProvider>
#include <QFileInfo>

#include <algorithm>

#include "anyfile/naming.h"

#import <AppKit/AppKit.h>
#include <CoreServices/CoreServices.h>

namespace anyfile::platform {

namespace {

NSURL *fileUrl(const QString &path) { return [NSURL fileURLWithPath:path.toNSString()]; }

QString displayName(NSURL *app) {
    // What Finder shows: localized, and without ".app" unless the user chose
    // to see extensions -- in which case it is stripped here anyway.
    QString s = QString::fromNSString([[NSFileManager defaultManager] displayNameAtPath:app.path]);
    if (s.endsWith(QLatin1String(".app"), Qt::CaseInsensitive)) s.chop(4);
    return s;
}

}  // namespace

QList<AppInfo> appsForFiles(const QStringList &paths) {
    QList<AppInfo> out;
    if (paths.isEmpty()) return out;
    const QFileInfo fi(paths.first());
    if (fi.isDir() && !fi.isBundle()) return out;

    @autoreleasepool {
        NSWorkspace *ws = [NSWorkspace sharedWorkspace];
        NSURL *url = fileUrl(fi.absoluteFilePath());
        NSURL *def = [ws URLForApplicationToOpenURL:url];

        NSArray<NSURL *> *all = nil;
        if (@available(macOS 12.0, *)) {
            all = [ws URLsForApplicationsToOpenURL:url];
        } else {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
            CFArrayRef a = LSCopyApplicationURLsForURL((__bridge CFURLRef)url, kLSRolesAll);
#pragma clang diagnostic pop
            // Without ARC, CFBridgingRelease() autoreleases what it returns.
            all = (NSArray<NSURL *> *)CFBridgingRelease(a);
        }

        QString defPath;
        if (def) {
            defPath = QString::fromNSString(def.path);
            out << AppInfo{defPath, displayName(def), true};
        }
        QList<AppInfo> rest;
        QStringList seen{defPath};
        for (NSURL *app in all) {
            const QString p = QString::fromNSString(app.path);
            // The same app can be registered from two places (a copy in
            // ~/Applications, an old build); Finder lists each path once.
            if (seen.contains(p)) continue;
            seen << p;
            rest << AppInfo{p, displayName(app), false};
        }
        std::sort(rest.begin(), rest.end(), [](const AppInfo &a, const AppInfo &b) {
            return naturalCompare(a.name, b.name) < 0;
        });
        out << rest;
    }
    return out;
}

QIcon appIcon(const AppInfo &app) {
    // Qt's icon provider on macOS asks NSWorkspace for the file's icon, which
    // for an .app bundle is the application's own icon.
    return QFileIconProvider().icon(QFileInfo(app.id));
}

bool openWith(const QStringList &paths, const AppInfo &app, QString *error) {
    if (paths.isEmpty()) return false;
    if (!QFileInfo(app.id).exists()) {
        if (error) *error = QStringLiteral("%1 is no longer installed.").arg(app.name);
        return false;
    }
    @autoreleasepool {
        NSMutableArray<NSURL *> *urls = [NSMutableArray arrayWithCapacity:NSUInteger(paths.size())];
        for (const QString &p : paths) [urls addObject:fileUrl(QFileInfo(p).absoluteFilePath())];
        NSWorkspaceOpenConfiguration *cfg = [NSWorkspaceOpenConfiguration configuration];
        // Asynchronous. A launch that fails later (a damaged app, a refusal
        // from Gatekeeper) is shown to the user by the system itself.
        [[NSWorkspace sharedWorkspace] openURLs:urls
                           withApplicationAtURL:fileUrl(app.id)
                                  configuration:cfg
                              completionHandler:nil];
    }
    return true;
}

bool canSetDefault() {
    if (@available(macOS 12.0, *)) return true;
    return false;
}

bool setDefaultApp(const QString &file, const AppInfo &app, QString *error) {
    if (@available(macOS 12.0, *)) {
        @autoreleasepool {
            // For the file's content type (its UTI), the same change as
            // Finder's Get Info > Open with > Change All.
            [[NSWorkspace sharedWorkspace]
                setDefaultApplicationAtURL:fileUrl(app.id)
              toOpenContentTypeOfFileAtURL:fileUrl(QFileInfo(file).absoluteFilePath())
                         completionHandler:^(NSError *e) {
                           if (e) NSLog(@"AnyFile: could not set the default application: %@", e);
                         }];
        }
        return true;
    }
    if (error) *error = QStringLiteral("Changing the default application needs macOS 12 or later.");
    return false;
}

bool showNativeChooser(QWidget *, const QString &) { return false; }

AppInfo appFromPath(const QString &path) {
    AppInfo a;
    a.id = QFileInfo(path).absoluteFilePath();
    @autoreleasepool {
        a.name = displayName(fileUrl(a.id));
    }
    return a;
}

}  // namespace anyfile::platform
