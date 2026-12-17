# AnyFile

[![build](https://github.com/scottpeterman/anyfileqt/actions/workflows/build.yml/badge.svg)](https://github.com/scottpeterman/anyfileqt/actions/workflows/build.yml)

A Windows-styled file manager for Linux, macOS and Windows. C++17 and Qt 6, with libarchive built in for compress and extract.

Explorer's layout and habits on every platform: a command bar, a folder tree with Quick access and This PC, an address bar with back/forward/up, Details and Icons views, Explorer's keyboard shortcuts and naming rules. One pane by default, as Explorer; Dual pane (Ctrl+\\, Cmd+\\ on macOS) puts a second one beside it, Total Commander style. An operation queue runs underneath.

## What works in 0.1.5

- **Folder tree**: every Quick access entry and volume expands into its folders, listed off the UI thread when first opened, so a dead network mount shows "Loading..." rather than freezing the window. The tree follows the main pane, expanding down to whatever folder it shows. Open folders are watched, and changes merge in without collapsing anything. Arrow keys navigate after a short pause, folders accept drops, and resting a drag on a folder opens it. On macOS, bundles (.app and the like) are files here, as in Finder.
- **Browsing**: details and icon views sharing one selection, folders first on every platform, natural sort (file2 before file10), per-folder search, hidden-items toggle, back/forward/up history, typed or relative paths in the address bar with folder completion.
- **File operations on a worker thread**: copy, move, delete to the Trash / Recycle Bin, permanent delete. One queue, run in order, with progress, speed, time left, pause and cancel.
  - Conflicts get Explorer's Replace / Skip / Keep both, with "Do this for all conflicts".
  - Copies are written under a temporary name and renamed into place, so a cancelled or failed copy leaves nothing behind and Replace never destroys the original before the new copy is complete.
  - A move on one volume is a rename, whatever the size of the tree.
  - Modification times and permissions are preserved, on folders as well as files. Pipes, sockets and devices inside a tree are reported and skipped, never opened.
  - Write errors that a network filesystem only reports when the file is closed (quota, disk full on the server) fail the copy rather than passing silently.
  - Deleting, or moving off a volume, a tree whose folders are read-only (Go's module cache is one) works for the owner. On macOS, extended attributes and ACLs are preserved too, including Finder tags and the quarantine flag. On Windows, CopyFileEx is used, which carries attributes and alternate data streams and lets SMB servers copy server-side.
  - Symlinks are copied as links and stay relative.
- **Clipboard interop**: cut/copy/paste of files in Explorer's, Dolphin's and Nautilus's formats, so a cut here pastes as a move there and the other way round.
- **Drag and drop** between panes and with other applications. The platform's rules decide copy versus move:
  - Windows and Linux: Ctrl copies, Shift moves.
  - macOS: Option copies, Command moves.
  - With no key held, a drop on the same volume moves and a drop on another volume copies.
- **Volumes** are scanned off the UI thread, so a dead NFS or SMB mount never freezes the window.
- **Properties** (Alt+Enter, or Cmd+I on macOS): type, location, size and size on disk, folder contents counted live in the background, dates, attributes, rename. On macOS and Linux a Permissions tab shows owner, group and mode, with an editable rwx grid.
- **Explorer's wording**: the Size column is whole KB, the Type column shows readable names rather than MIME types, and every size label uses one formatter.
- **Icons**: the command bar icons are drawn in code, so they look the same on every platform and follow light and dark mode. So is the app icon: `assets/make_icons.py` draws it with cairo and writes the macOS `.icns` (on Apple's icon grid), the Windows `.ico` and the Linux hicolor PNGs. Change it there and re-run.
- **Open with**: the right-click menu lists every application the system has registered for the file, default first, with "Choose another app..." for anything else. The list comes from the platform's own registry, so it matches Finder's, Explorer's or the desktop's:
  - macOS: Launch Services. "Always use this app" changes the default for the file's type, as Get Info > Change All does (macOS 12 and later).
  - Windows: the shell's association handlers, as in Explorer's Open with submenu. "Choose another app" is Windows' own dialog, which alone may change a default.
  - Linux: the freedesktop .desktop and mimeapps.list specs, read directly with no GLib. "Always use this app" writes `~/.config/mimeapps.list`, which `xdg-open` and the desktop read too.
- **Compress and extract**: from the right-click menu, through the same queue as copy, with progress, pause and cancel.
  - *Extract here* follows Archive Utility's rule: an archive holding one item puts that item beside it; anything else goes into a folder named after the archive. *Extract to "name/"* always makes the folder. *Extract to...* asks where. A name already taken gets " (2)", so nothing is overwritten.
  - Reads zip, 7z, rar, tar (plain, .gz, .bz2, .xz, .zst), single .gz/.bz2/.xz/.zst files, iso, cab, cpio, xar, lzh and jar.
  - *Compress to* makes zip, tar.gz, tar.xz or tar.zst from any mix of files and folders. Permissions, times (folders included), symlinks and Unicode names survive the round trip.
  - An archive's entries cannot write outside the folder they are extracted into: names with ".." are refused, nothing is written through a symlink the archive itself made, and pipes, devices and setuid bits are not created.
  - A cancelled or failed compress or extract leaves nothing behind. Password-protected archives are reported as such; opening them is not supported yet.
- **Running programs**: double-click runs a program on every platform. Windows and macOS do this themselves. On Linux, where `xdg-open` never runs anything, AnyFile follows GNOME Files: a compiled program (ELF, AppImages included) with its execute bit set runs in its own folder. An executable script asks whether to *Run in Terminal*, *Run*, or *Open* it. Right-click any program for *Run* or *Run in terminal*; the terminal stays open afterwards with the exit status. The terminal is `$TERMINAL` if set, otherwise the first installed of x-terminal-emulator, gnome-terminal, konsole, xfce4-terminal and the other common ones. On a Chromebook, install one in the Linux container (`sudo apt install xterm`), since ChromeOS's Terminal app cannot be started from Linux.
- **Extras**: Show in Explorer/Finder/Files, Open in Terminal, Copy as path.
- **About**: Help > About AnyFile shows the version, the GPL notice and how Qt is used. Its Licenses button lists every license text, compiled into the application, so it works from any build. Help > About Qt is there too.

## Not yet

- The Explorer shell context menu (7-Zip, Git, cloud-sync verbs).
- Thumbnails.
- Browsing the Recycle Bin from inside AnyFile.
- Quick Look.
- Password-protected archives: they are reported as protected, not opened.
- Creating 7z archives. They can be extracted.

These belong in `app/platform/`; see the note at the top of `app/platform/platform.h`.

## Build

The first configure downloads and builds libarchive, zlib, bzip2, xz and zstd (about a minute on two cores), from the pinned and hash-checked releases in `cmake/ThirdParty.cmake`. They are kept in a per-user cache, so later builds skip this, including clean builds and a freshly replaced source tree. The cache is `~/Library/Caches/anyfileqt` on macOS, `~/.cache/anyfileqt` on Linux and `%LOCALAPPDATA%\anyfileqt` on Windows. `-DANYFILE_THIRDPARTY_DIR=<dir>` puts it elsewhere.

On macOS and Linux, one script configures, builds, quits any running copy and relaunches. If the build fails it stops and prints the compiler errors:

```bash
./scripts/build.sh
```

Add `--test` to run the suites first, `--clean` to start from an empty `build/`, `--no-run` to build only. The full log is in `build/build.log`.

By hand:

Qt 6.2 or newer, CMake 3.21 or newer, and a C and C++ compiler. The first configure needs network access to github.com and sourceware.org, to fetch the libarchive set.

macOS:

```bash
cmake -S . -B build -DCMAKE_PREFIX_PATH=$HOME/Qt/<version>/macos
cmake --build build -j
ctest --test-dir build --output-on-failure
open build/app/anyfile.app
```

Linux:

```bash
cmake -S . -B build -DCMAKE_PREFIX_PATH=$HOME/Qt/<version>/gcc_64
cmake --build build -j
ctest --test-dir build --output-on-failure
./build/app/anyfile
```

Windows, from an "x64 Native Tools Command Prompt for VS 2022":

```bat
cmake -S . -B build -DCMAKE_PREFIX_PATH=C:\Qt\<version>\msvc2022_64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

## Packaging

Each script builds Release, deploys Qt beside the binary, runs `anyfile --check` from the packaged copy and checks that Qt resolves inside the package:

| Platform | Command | Output |
|---|---|---|
| macOS | `./scripts/bundle-mac.sh --zip`, or `--sign "Developer ID Application: ..." --dmg` | a signed `.app` in a zip or dmg |
| Linux | `./scripts/bundle-linux.sh` | a relocatable tarball with `install.sh` |
| Windows | `scripts\bundle-windows.bat --zip` | an unzip-and-run folder |

## Continuous integration and releases

Every push to `main` builds, tests and packages on Linux, macOS (arm64) and Windows through `.github/workflows/build.yml`, with Qt 6.10.3. The packages are attached to each run as artifacts. The libarchive set is cached between runs, keyed on `cmake/ThirdParty.cmake`.

To publish a release, bump `project(VERSION)` in `CMakeLists.txt`, commit, tag the commit, and push both together. The tag's run then builds once and creates the GitHub release with all three packages:

```bash
git tag v0.1.5 && git push --atomic origin main v0.1.5
```

## Layout

```
core/              anyfile::core, QtCore and libarchive, tested headless
  fileop           the copy/move/trash/delete engine
  archive          archive names: what is one, what it extracts to
  archiveops       compress and extract, as FileJob kinds
  operationqueue   one worker at a time
  clipboard        the platform clipboard formats
  volumes          the off-thread volume scan
  naming           Explorer's names: "x - Copy", "x (2)", natural order
app/               the Widgets application
  filepane         one pane: address row, views, status line
  fsproxy          folders-first sort, root-only search, drops to the queue
  navpane          the folder tree: Quick access and This PC
  opspanel         the progress strip and the conflict dialog
  openwithdialog   "Choose another app"
  aboutdialog      About AnyFile and the Licenses window
  mainwindow       actions, menus, command bar, settings
  platform/        everything that is one OS's business:
    openwith_*     Open with on each OS (xdgapps: the freedesktop specs)
assets/            the app icon, every format, and make_icons.py that draws it
cmake/             ThirdParty.cmake: libarchive and its codecs
licenses/          every license text, shipped and compiled in
scripts/           build.sh, bundle-mac.sh, bundle-linux.sh, bundle-windows.bat
```

Settings live in `~/.anyfileqt/settings.ini` on every platform; `ANYFILEQT_CONFIG_DIR` overrides the directory.

## License

GPL-3.0. Qt is used under the LGPL-3.0, linked dynamically. libarchive, zlib, bzip2, liblzma and zstd are linked statically, under their own permissive licenses. See `THIRD_PARTY_NOTICES.md`, the texts in `licenses/`, or Help > About AnyFile > Licenses.
