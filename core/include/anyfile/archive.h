// core/include/anyfile/archive.h
//
// The naming side of compress and extract: which files are archives, what an
// archive's contents are called once extracted, and what a new archive is
// called. The work itself is FileJob's (OpKind::Compress and OpKind::Extract,
// in archiveops.cpp), on libarchive.
#pragma once

#include <QString>
#include <QStringList>

namespace anyfile {

// The formats Compress creates. Extract reads every format libarchive does.
enum class ArchiveFormat { Zip, TarGz, TarXz, TarZst };

// ".zip", ".tar.gz", ".tar.xz", ".tar.zst".
QString archiveSuffix(ArchiveFormat f);

// By name: .zip .7z .rar .tar and its compressed forms (.tar.gz .tgz .tar.bz2
// .tbz2 .tar.xz .txz .tar.zst .tzst), single compressed files (.gz .bz2 .xz
// .zst), and .iso .cab .cpio .xar .lzh .jar.
bool isArchiveFile(const QString &path);

// The name an archive's contents get: "photos.tar.gz" -> "photos",
// "notes.txt.gz" -> "notes.txt", "site.zip" -> "site".
QString archiveStem(const QString &fileName);

// The name, without suffix, for a new archive of these items: a folder's own
// name, a file's name without its extension (Explorer's "report.zip" for
// report.docx), "Archive" for several.
QString defaultArchiveBase(const QStringList &sources);

}  // namespace anyfile
