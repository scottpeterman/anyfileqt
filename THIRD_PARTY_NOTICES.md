# Third-party notices

AnyFile is licensed under the GNU General Public License v3.0 (see `LICENSE`).

It links Qt dynamically, and libarchive with four compression libraries
statically. The libarchive set is built from the pinned release tarballs named in
`cmake/ThirdParty.cmake`, unmodified.

## Qt 6

- Components: Qt Core, Qt Gui, Qt Widgets, and the platform plugins deployed with them
- Copyright: The Qt Company Ltd. and other contributors
- License: GNU Lesser General Public License v3.0 (`licenses/LGPL-3.0.txt`), which
  incorporates the GNU General Public License v3.0 (`licenses/GPL-3.0.txt`)
- Source: https://download.qt.io/official_releases/qt/ and https://code.qt.io/

Qt is linked dynamically. The Qt libraries shipped beside the application are
unmodified, and you may replace them with your own build of the same Qt version.
The Qt source matching each release is available from the URLs above.

On Linux packages, the ICU libraries are copied along with Qt
(Unicode License V3, https://www.unicode.org/license.txt).

## libarchive 3.8.11

- Compress and extract
- Copyright: Tim Kientzle and the libarchive contributors
- License: BSD 2-Clause (`licenses/libarchive.txt`)
- Source: https://github.com/libarchive/libarchive

## zlib 1.3.2

- Copyright: Jean-loup Gailly and Mark Adler
- License: zlib License (`licenses/zlib.txt`)
- Source: https://github.com/madler/zlib

## bzip2 1.0.8

- Copyright: Julian R Seward
- License: bzip2 License, BSD-style (`licenses/bzip2.txt`)
- Source: https://sourceware.org/bzip2/

## liblzma, from XZ Utils 5.8.5

- License: BSD Zero Clause (`licenses/xz-liblzma-0BSD.txt`). Only liblzma is used;
  none of the XZ Utils command-line tools are built.
- Source: https://github.com/tukaani-project/xz

## zstd 1.5.7

- Copyright: Meta Platforms, Inc. and affiliates
- License: BSD 3-Clause, chosen from zstd's BSD-or-GPLv2 dual licence (`licenses/zstd-BSD.txt`)
- Source: https://github.com/facebook/zstd
