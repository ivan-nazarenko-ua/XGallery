#ifndef SCANNERDETAIL_H
#define SCANNERDETAIL_H

#include <QString>
#include <QStringList>

class QDir;

// Helpers shared by the files of the Scanner module; not part of its interface (scanner.h).
namespace Scanner::detail {

// The folder on disk, the same whatever path (junction, symlink, mount) leads to it.
QString folderIdentity(const QString &path);

// sha256 + size: what identifies the same content at another path.
QString contentKey(const QString &sha256, qint64 size);

// Hex sha256 of the file's content, empty if it can't be read.
QString sha256Of(const QString &path);

// The program's folder (exe, DLLs, portable DB) or anything inside it. Nothing there is a
// user's file, even when a gallery root contains it (portable mode on a USB stick).
// path must be absolute.
bool isInProgramFolder(const QString &path);

// Service files that never belong in a gallery (Thumbs.db, desktop.ini, ...).
// Records of such files already in the DB are dropped by the next rescan as "missing".
// The program's folder, its own DB (with the SQLite side files) and the thumbnail cache next to
// the DB are excluded too (a gallery root may contain AppData). A bare file name is checked by
// its suffix only.
bool isExcluded(const QString &path);

// Windows device names can't be folder names, with an extension either ("CON", "nul.old").
bool isReservedName(const QString &name);

// Import creates a folder with a reserved name with '_' after the name: "CON" -> "CON_",
// "con.old" -> "con_.old". The tag stays without it (folderTagName).
QString safeFolderName(const QString &name);

// The tag-giving name of a folder: undoes safeFolderName.
QString folderTagName(const QString &folder);

// Every folder between the root and the file becomes a tag.
// Commas separate tags in the search fields, so "name,1" becomes the tag "name 1".
QStringList tagsFromRelativePath(const QString &relativePath);

// "name.ext" -> "name (1).ext", "name (2).ext", ... until the name is free.
QString freeFileName(const QDir &dir, const QString &fileName);

} // namespace Scanner::detail

#endif // SCANNERDETAIL_H
