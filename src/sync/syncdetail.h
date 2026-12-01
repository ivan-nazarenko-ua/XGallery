#ifndef SYNCDETAIL_H
#define SYNCDETAIL_H

#include "sync/foldersync.h"

#include <QLatin1String>
#include <QString>

namespace FolderSync::detail {

// Helpers shared by the files of the FolderSync module; not part of its interface (foldersync.h).

class Progress;

inline constexpr qint64 ChunkSize = 1 << 20;
inline constexpr qint64 PercentFrom = 16 << 20; // files at least this big show how far the current one is
inline constexpr qint64 StepWeight = 1 << 20;   // a delete or a move counts like a megabyte copied

// The job's own temporary files: never compared, never imported.
inline const QLatin1String PartSuffix(".xgsync-part");
inline const QLatin1String AsideSuffix(".xgsync-tmp");

// The module's UI texts (context "FolderSync").
QString tr(const char *text);

// Windows paths: "Море" and "море" are one folder.
QString pathKey(const QString &path);

// sha256 + size: what identifies the same content at another path.
QString contentKey(const QString &sha256, qint64 size);

// Parts of a relative, '/'-separated path: "a/b/c.jpg" -> "a/b", "c.jpg"; joined("a/b", "c.jpg") puts them together.
QString parentOf(const QString &relative);

QString nameOf(const QString &relative);

QString joined(const QString &dir, const QString &name);

// A relative path as the user reads it (native separators).
QString shown(const QString &relative);

// Waits while paused; true = stop.
bool stopRequested(Control *control);

// The progress text, with how far the current file is when it is big (PercentFrom).
QString withPercent(const QString &text, qint64 done, qint64 size);

// sha256 read chunk by chunk (progress; a stop works in the middle of a big file). Empty on a read error or a stop.
QString hashFile(const QString &path, Progress &progress, Control *control, const QString &text, bool *stopped);

// The job's own .xgsync-part / .xgsync-tmp files.
bool isOwnTemporary(const QString &path);

} // namespace FolderSync::detail

#endif // SYNCDETAIL_H
