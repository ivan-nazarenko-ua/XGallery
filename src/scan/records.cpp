#include "scan/scanner.h"
#include "scan/scannerdetail.h"
#include "scan/tagwriter.h"

#include <QFileInfo>
#include <QSqlError>
#include <QSqlQuery>

// Records written for files other modules put into the gallery (folder sync).

namespace Scanner {

using namespace detail;

qint64 addRecord(const QSqlDatabase &db, qint64 galleryId, const QString &relativePath, qint64 size, qint64 mtime,
                 const QString &sha256, qint64 addedAt, QString *error)
{
    QSqlQuery insert(db);
    insert.prepare("INSERT INTO images(gallery_id, path, name, size, mtime, sha256, added_at, updated_at) "
                   "VALUES(?, ?, ?, ?, ?, ?, ?, ?)");
    insert.addBindValue(galleryId);
    insert.addBindValue(relativePath);
    insert.addBindValue(QFileInfo(relativePath).fileName());
    insert.addBindValue(size);
    insert.addBindValue(mtime);
    insert.addBindValue(sha256);
    insert.addBindValue(addedAt);
    insert.addBindValue(addedAt); // updated_at: new = just changed
    if (!insert.exec()) {
        *error = insert.lastError().text();
        return 0;
    }
    const qint64 id = insert.lastInsertId().toLongLong();
    TagWriter tagWriter(db, galleryId);
    return tagWriter.addTags(id, tagsFromRelativePath(relativePath), error) ? id : 0;
}

bool moveRecord(const QSqlDatabase &db, qint64 galleryId, qint64 imageId, const QString &oldPath,
                const QString &newPath, qint64 mtime, QString *error)
{
    QSqlQuery move(db);
    move.prepare("UPDATE images SET path = ?, name = ?, mtime = ? WHERE id = ? AND gallery_id = ?");
    move.addBindValue(newPath);
    move.addBindValue(QFileInfo(newPath).fileName());
    move.addBindValue(mtime);
    move.addBindValue(imageId);
    move.addBindValue(galleryId);
    if (!move.exec()) {
        *error = move.lastError().text();
        return false;
    }
    QSqlQuery dropFolderTag(db);
    dropFolderTag.prepare("DELETE FROM image_tags WHERE image_id = ? AND tag_id IN "
                          "(SELECT id FROM tags WHERE gallery_id = ? AND name = ?)");
    const QStringList newFolders = tagsFromRelativePath(newPath);
    for (const QString &folder : tagsFromRelativePath(oldPath)) {
        if (newFolders.contains(folder)) {
            continue;
        }
        dropFolderTag.addBindValue(imageId);
        dropFolderTag.addBindValue(galleryId);
        dropFolderTag.addBindValue(folder);
        if (!dropFolderTag.exec()) {
            *error = dropFolderTag.lastError().text();
            return false;
        }
    }
    TagWriter tagWriter(db, galleryId);
    return tagWriter.addTags(imageId, newFolders, error);
}

} // namespace Scanner
