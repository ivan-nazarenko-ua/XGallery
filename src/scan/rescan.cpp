#include "core/collections.h"
#include "core/thumbcache.h"
#include "db/database.h"
#include "scan/scanner.h"
#include "scan/scannerdetail.h"
#include "scan/tagwriter.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <QSqlError>
#include <QSqlQuery>
#include <QThread>
#include <QTimeZone>

// Rescan: the gallery's records follow the files on disk.

namespace Scanner {

using namespace detail;

namespace {

struct KnownFile
{
    qint64 id;
    qint64 size;
    qint64 mtime;
    QString sha256;
};

// A file found on disk that has no record yet.
struct NewFile
{
    QString relative;
    QString name;
    qint64 size;
    qint64 mtime;
    QString sha256;
};

ScanStats doRescan(QPromise<ScanStats> &promise, QSqlDatabase &db, qint64 galleryId,
                   const QString &rootFolder, bool followLinks)
{
    ScanStats stats;
    const QDir root(rootFolder);
    if (!root.exists()) {
        stats.error = QCoreApplication::translate("Scanner", "Папка не існує: %1").arg(rootFolder);
        return stats;
    }

    // 1. What we already know.
    QHash<QString, KnownFile> known;
    {
        QSqlQuery q(db);
        q.prepare("SELECT id, path, size, mtime, sha256 FROM images WHERE gallery_id = ?");
        q.addBindValue(galleryId);
        if (!q.exec()) {
            stats.error = q.lastError().text();
            return stats;
        }
        while (q.next()) {
            known.insert(q.value(1).toString(),
                         {q.value(0).toLongLong(), q.value(2).toLongLong(), q.value(3).toLongLong(),
                          q.value(4).toString()});
        }
    }

    // 2. What is on disk.
    promise.setProgressRange(0, 0);
    promise.setProgressValueAndText(0, QCoreApplication::translate("Scanner", "Шукаю файли…"));
    QStringList files;
    // Every file, whatever its type. Hidden/system ones too: Windows sometimes marks
    // ordinary files that way (and hidden folders are then also walked into).
    // Folder links only with the setting; never in circles (Scanner::forEachFile).
    const bool complete = Scanner::forEachFile(rootFolder, followLinks, [&](const QString &path) {
        if (isExcluded(path)) {
            return true;
        }
        files << path;
        if (files.size() % 500 == 0) {
            promise.setProgressValueAndText(
                0, QCoreApplication::translate("Scanner", "Шукаю файли… знайдено %1").arg(files.size()));
        }
        return !promise.isCanceled();
    });
    if (!complete) {
        return stats;
    }

    // 3. Sync.
    if (!db.transaction()) {
        stats.error = db.lastError().text();
        return stats;
    }

    QSqlQuery insert(db);
    // One timestamp for the whole run, so "newest first" keeps a batch together.
    const qint64 addedAt = QDateTime::currentSecsSinceEpoch();
    insert.prepare("INSERT INTO images(gallery_id, path, name, size, mtime, sha256, added_at, updated_at) "
                   "VALUES(?, ?, ?, ?, ?, ?, ?, ?)");
    QSqlQuery update(db);
    update.prepare("UPDATE images SET size = ?, mtime = ?, sha256 = ? WHERE id = ?");
    TagWriter tagWriter(db, galleryId);

    auto rollback = [&](const QString &error) {
        stats.error = error;
        db.rollback();
        return stats;
    };

    promise.setProgressRange(0, int(files.size()));
    QList<NewFile> newFiles;
    QStringList goneContent; // content of removed records and of rewritten files: their cached thumbnails
    QSet<QString> seen;
    seen.reserve(files.size());
    for (int i = 0; i < files.size(); ++i) {
        if (promise.isCanceled()) {
            return rollback(QCoreApplication::translate("Scanner", "Скасовано"));
        }

        const QString &absolute = files.at(i);
        const QString relative = root.relativeFilePath(absolute);
        if (i % 20 == 0) {
            promise.setProgressValueAndText(
                i, QCoreApplication::translate("Scanner", "Обробляю %1 з %2\n%3")
                       .arg(i + 1).arg(files.size()).arg(relative));
        }

        const QFileInfo fi(absolute);
        const qint64 size = fi.size();
        const qint64 mtime = fi.lastModified(QTimeZone::UTC).toMSecsSinceEpoch();
        seen.insert(relative);

        const auto k = known.constFind(relative);
        if (k != known.constEnd() && k->size == size && k->mtime == mtime) {
            ++stats.unchanged;
            continue;
        }

        const QString hash = sha256Of(absolute);
        if (hash.isEmpty()) {
            ++stats.failed;
            continue;
        }

        if (k != known.constEnd()) {
            // Same path, new content: keeps its folder tags (same path) and manual edits.
            update.addBindValue(size);
            update.addBindValue(mtime);
            update.addBindValue(hash);
            update.addBindValue(k->id);
            if (!update.exec()) {
                return rollback(update.lastError().text());
            }
            goneContent << k->sha256;
            ++stats.updated;
        } else {
            newFiles.append({relative, fi.fileName(), size, mtime, hash}); // decided below
        }
    }
    promise.setProgressValueAndText(int(files.size()),
                                    QCoreApplication::translate("Scanner", "Прибираю видалені файли…"));

    // 4. Moved/renamed files: a record whose file disappeared plus a new file with the same
    //    content (sha256 + size). Only unambiguous 1:1 pairs count; copies stay new files.
    //    The record keeps its id and manual tags; folder tags follow the new path.
    QHash<QString, QStringList> missingByContent; // content key -> old relative paths
    for (auto k = known.constBegin(); k != known.constEnd(); ++k) {
        if (!seen.contains(k.key())) {
            missingByContent[contentKey(k->sha256, k->size)] << k.key();
        }
    }
    QHash<QString, int> newByContent;
    for (const NewFile &file : std::as_const(newFiles)) {
        ++newByContent[contentKey(file.sha256, file.size)];
    }

    QSqlQuery move(db);
    move.prepare("UPDATE images SET path = ?, name = ?, size = ?, mtime = ? WHERE id = ?");
    QSqlQuery dropFolderTag(db);
    dropFolderTag.prepare("DELETE FROM image_tags WHERE image_id = ? AND tag_id IN "
                          "(SELECT id FROM tags WHERE gallery_id = ? AND name = ?)");
    QSet<QString> movedFrom;
    QList<qint64> retagged; // new and moved files: their tags (so their collection) changed

    for (const NewFile &file : std::as_const(newFiles)) {
        const QString key = contentKey(file.sha256, file.size);
        const QStringList oldPaths = missingByContent.value(key);
        QString error;

        if (oldPaths.size() == 1 && newByContent.value(key) == 1) {
            const QString &oldPath = oldPaths.first();
            const qint64 imageId = known.value(oldPath).id;
            move.addBindValue(file.relative);
            move.addBindValue(file.name);
            move.addBindValue(file.size);
            move.addBindValue(file.mtime);
            move.addBindValue(imageId);
            if (!move.exec()) {
                return rollback(move.lastError().text());
            }

            // Old folder names that are not on the new path stop being tags of this file.
            const QStringList newFolders = tagsFromRelativePath(file.relative);
            for (const QString &folder : tagsFromRelativePath(oldPath)) {
                if (newFolders.contains(folder)) {
                    continue;
                }
                dropFolderTag.addBindValue(imageId);
                dropFolderTag.addBindValue(galleryId);
                dropFolderTag.addBindValue(folder);
                if (!dropFolderTag.exec()) {
                    return rollback(dropFolderTag.lastError().text());
                }
            }
            if (!tagWriter.addTags(imageId, newFolders, &error)) {
                return rollback(error);
            }
            movedFrom.insert(oldPath);
            retagged << imageId;
            ++stats.moved;
            continue;
        }

        insert.addBindValue(galleryId);
        insert.addBindValue(file.relative);
        insert.addBindValue(file.name);
        insert.addBindValue(file.size);
        insert.addBindValue(file.mtime);
        insert.addBindValue(file.sha256);
        insert.addBindValue(addedAt);
        insert.addBindValue(addedAt); // updated_at: new = just changed
        if (!insert.exec()) {
            return rollback(insert.lastError().text());
        }
        // Folder tags only for new files: changed ones keep theirs (same path) and manual edits.
        const qint64 newId = insert.lastInsertId().toLongLong();
        if (!tagWriter.addTags(newId, tagsFromRelativePath(file.relative), &error)) {
            return rollback(error);
        }
        retagged << newId;
        ++stats.added;
    }
    QList<Collections::Move> moves;
    {
        QString error;
        if (!Collections::retag(db, retagged, &moves, &error)) {
            return rollback(error);
        }
    }

    // 5. Forget files that disappeared (image_tags go away via ON DELETE CASCADE).
    QSqlQuery remove(db);
    remove.prepare("DELETE FROM images WHERE id = ?");
    for (auto k = known.constBegin(); k != known.constEnd(); ++k) {
        if (seen.contains(k.key()) || movedFrom.contains(k.key())) {
            continue;
        }
        {
            QString error;
            if (!Collections::removing(db, k->id, &moves, &error)) { // its collection is touched by sync
                return rollback(error);
            }
        }
        remove.addBindValue(k->id);
        if (!remove.exec()) {
            return rollback(remove.lastError().text());
        }
        goneContent << k->sha256;
        ++stats.removed;
    }

    {
        QString error;
        // Collections after the removals: a moved folder hands its collection on.
        if (!Db::deleteUnusedTags(db, galleryId, &error) || !Collections::sync(db, galleryId, moves, &error)) {
            return rollback(error);
        }
    }

    if (!db.commit()) {
        return rollback(db.lastError().text());
    }
    ThumbCache::removeUnused(db, goneContent);
    return stats;
}

} // namespace

void rescan(QPromise<ScanStats> &promise, qint64 galleryId, const QString &rootFolder, bool followLinks)
{
    const QString connection = QStringLiteral("xgallery_scan_%1")
                                   .arg(quintptr(QThread::currentThreadId()));
    ScanStats stats;
    {
        QSqlDatabase db = Db::open(connection);
        if (!db.isOpen()) {
            stats.error = Db::lastError();
        } else {
            stats = doRescan(promise, db, galleryId, rootFolder, followLinks);
        }
    }
    Db::close(connection);
    promise.addResult(stats);
}

} // namespace Scanner
