#ifndef FILEOPS_H
#define FILEOPS_H

#include "scan/scanner.h"
#include "sync/foldersync.h"

#include <QString>

class QDir;

namespace FolderSync::detail {

// File operations of a sync: delete (Recycle Bin first), chunked copy, free names.

class Progress;

enum class Removal { Gone, DeletedPermanently, Left, Stop };

// Deletes one file like the program deletes user files: Recycle Bin, or permanently only with the user's yes.
Removal removeFile(const QString &path, const Scanner::TrashQuestion &ask, bool *allPermanently, QString *error);

enum class CopyOutcome { Done, Failed, Stopped };

// Copies source into the new file `part` chunk by chunk (progress; a stop removes the part), keeping the
// source's modification time. *sha256: the content's hash, when asked for.
CopyOutcome copyToPart(const QString &source, const QString &part, Progress &progress, Control *control,
                       const QString &text, QString *sha256, QString *error);

// "name<suffix>", "name<suffix>1", ... : a name no file in dir has.
QString freeName(const QDir &dir, const QString &name, const QString &suffix);

// Modification time in ms since the epoch (UTC).
qint64 mtimeOf(const QString &path);

// "name.ext" -> "name (1).ext", "name (2).ext", ... like Windows: the first name no file in dir has.
QString numberedName(const QDir &dir, const QString &fileName);

} // namespace FolderSync::detail

#endif // FILEOPS_H
