#include "core/collections.h"
#include "core/thumbcache.h"
#include "db/database.h"
#include "db/detail.h"

#include <QSqlError>
#include <QSqlQuery>

// File records: tags, rename, rewrite, delete.

namespace Db {

using namespace detail;

bool saveImageMeta(qint64 galleryId, qint64 imageId, const QStringList &tags)
{
    QSqlDatabase db = mainDb();
    if (!db.transaction()) {
        lastErrorText() = db.lastError().text();
        return false;
    }

    auto ok = [&] {
        QSqlQuery q(db);
        q.prepare("SELECT 1 FROM images WHERE id = ? AND gallery_id = ?");
        q.addBindValue(imageId);
        q.addBindValue(galleryId);
        if (!exec(q)) {
            return false;
        }
        if (!q.next()) {
            lastErrorText() = QStringLiteral("No such file record");
            return false;
        }
        q.finish();

        q.prepare("DELETE FROM image_tags WHERE image_id = ?");
        q.addBindValue(imageId);
        if (!exec(q)) {
            return false;
        }

        QSqlQuery insertTag(db), selectTag(db), link(db);
        insertTag.prepare("INSERT OR IGNORE INTO tags(gallery_id, name) VALUES(?, ?)");
        selectTag.prepare("SELECT id FROM tags WHERE gallery_id = ? AND name = ?");
        link.prepare("INSERT OR IGNORE INTO image_tags(image_id, tag_id) VALUES(?, ?)");
        for (const QString &tag : normalized(tags)) {
            insertTag.addBindValue(galleryId);
            insertTag.addBindValue(tag);
            if (!exec(insertTag)) {
                return false;
            }
            selectTag.addBindValue(galleryId);
            selectTag.addBindValue(tag);
            if (!exec(selectTag) || !selectTag.next()) {
                return false;
            }
            const qint64 tagId = selectTag.value(0).toLongLong();
            selectTag.finish();
            link.addBindValue(imageId);
            link.addBindValue(tagId);
            if (!exec(link)) {
                return false;
            }
        }

        if (!Collections::update(db, galleryId, {imageId}, &lastErrorText())) {
            return false;
        }

        // Tags nobody uses any more disappear from the gallery.
        return deleteUnusedTags(db, galleryId, &lastErrorText());
    }();

    if (ok && db.commit()) {
        return true;
    }
    if (ok) {
        lastErrorText() = db.lastError().text();
    }
    db.rollback();
    return false;
}

QList<ImageRecord> imagesByIds(qint64 galleryId, const QList<qint64> &imageIds)
{
    QList<ImageRecord> result;
    if (imageIds.isEmpty()) {
        return result;
    }
    QStringList ids;
    for (qint64 id : imageIds) {
        ids << QString::number(id); // numbers only, safe to inline
    }
    QSqlQuery q(mainDb());
    q.prepare("SELECT id, path, size, sha256 FROM images WHERE gallery_id = ? AND id IN (" + ids.join(',')
              + ") ORDER BY path COLLATE NOCASE");
    q.addBindValue(galleryId);
    if (exec(q)) {
        while (q.next()) {
            result.append({q.value(0).toLongLong(), q.value(1).toString(), q.value(2).toLongLong(),
                           q.value(3).toString()});
        }
    }
    return result;
}

bool applyTagChanges(qint64 galleryId, const QList<qint64> &imageIds,
                     const QStringList &added, const QStringList &removed)
{
    QSqlDatabase db = mainDb();
    if (!db.transaction()) {
        lastErrorText() = db.lastError().text();
        return false;
    }

    const bool ok = [&] {
        QSqlQuery insertTag(db), link(db), unlink(db), cleanup(db);
        insertTag.prepare("INSERT OR IGNORE INTO tags(gallery_id, name) VALUES(?, ?)");
        link.prepare("INSERT OR IGNORE INTO image_tags(image_id, tag_id) "
                     "SELECT ?, id FROM tags WHERE gallery_id = ? AND name = ?");
        unlink.prepare("DELETE FROM image_tags WHERE image_id = ? AND tag_id IN "
                       "(SELECT id FROM tags WHERE gallery_id = ? AND name = ?)");

        for (const QString &tag : normalized(added)) {
            insertTag.addBindValue(galleryId);
            insertTag.addBindValue(tag);
            if (!exec(insertTag)) {
                return false;
            }
            for (qint64 id : imageIds) {
                link.addBindValue(id); // OR IGNORE: already there -> stays once
                link.addBindValue(galleryId);
                link.addBindValue(tag);
                if (!exec(link)) {
                    return false;
                }
            }
        }
        for (const QString &tag : normalized(removed)) {
            for (qint64 id : imageIds) {
                unlink.addBindValue(id);
                unlink.addBindValue(galleryId);
                unlink.addBindValue(tag);
                if (!exec(unlink)) {
                    return false;
                }
            }
        }
        if (!Collections::update(db, galleryId, imageIds, &lastErrorText())) {
            return false;
        }
        return deleteUnusedTags(db, galleryId, &lastErrorText());
    }();

    if (ok && db.commit()) {
        return true;
    }
    if (ok) {
        lastErrorText() = db.lastError().text();
    }
    db.rollback();
    return false;
}

bool updateImageFile(qint64 galleryId, const QString &relativePath, qint64 size, qint64 mtime,
                     const QString &sha256)
{
    QSqlQuery q(mainDb());
    q.prepare("SELECT sha256 FROM images WHERE gallery_id = ? AND path = ?");
    q.addBindValue(galleryId);
    q.addBindValue(relativePath);
    const QString oldSha256 = exec(q) && q.next() ? q.value(0).toString() : QString();
    q.finish();

    q.prepare("UPDATE images SET size = ?, mtime = ?, sha256 = ? WHERE gallery_id = ? AND path = ?");
    q.addBindValue(size);
    q.addBindValue(mtime);
    q.addBindValue(sha256);
    q.addBindValue(galleryId);
    q.addBindValue(relativePath);
    if (!exec(q)) {
        return false;
    }
    if (oldSha256 != sha256) {
        ThumbCache::removeUnused(mainDb(), {oldSha256}); // the picture changed (rotation)
    }
    return true;
}

bool renameImage(qint64 galleryId, qint64 imageId, const QString &relativePath, const QString &name)
{
    QSqlQuery q(mainDb());
    q.prepare("UPDATE images SET path = ?, name = ? WHERE gallery_id = ? AND id = ?");
    q.addBindValue(relativePath);
    q.addBindValue(name);
    q.addBindValue(galleryId);
    q.addBindValue(imageId);
    return exec(q);
}

bool deleteImages(qint64 galleryId, const QList<qint64> &imageIds)
{
    QSqlDatabase db = mainDb();
    if (!db.transaction()) {
        lastErrorText() = db.lastError().text();
        return false;
    }
    bool ok = true;
    QStringList hashes;
    {
        QSqlQuery q(db);
        q.prepare("SELECT sha256 FROM images WHERE id = ? AND gallery_id = ?");
        for (qint64 id : imageIds) {
            q.addBindValue(id);
            q.addBindValue(galleryId);
            ok = exec(q);
            if (!ok) {
                break;
            }
            if (q.next()) {
                hashes << q.value(0).toString();
            }
            q.finish();
        }
        QList<Collections::Move> moves; // the collections that lose files: touched by sync
        q.prepare("DELETE FROM images WHERE id = ? AND gallery_id = ?"); // image_tags: ON DELETE CASCADE
        for (qint64 id : ok ? imageIds : QList<qint64>{}) {
            ok = Collections::removing(db, id, &moves, &lastErrorText());
            if (!ok) {
                break;
            }
            q.addBindValue(id);
            q.addBindValue(galleryId);
            ok = exec(q);
            if (!ok) {
                break;
            }
        }
        if (ok) {
            ok = deleteUnusedTags(db, galleryId, &lastErrorText())
                 && Collections::sync(db, galleryId, moves, &lastErrorText()); // emptied collections go away
        }
    }
    if (ok && db.commit()) {
        ThumbCache::removeUnused(db, hashes);
        return true;
    }
    if (ok) {
        lastErrorText() = db.lastError().text();
    }
    db.rollback();
    return false;
}

} // namespace Db
