#include "sync/gallerywriter.h"

#include "core/thumbcache.h"
#include "db/database.h"
#include "scan/scanner.h"

#include <QSqlError>
#include <QSqlQuery>

namespace FolderSync::detail {

bool GalleryWriter::begin(QString *error)
{
    if (m_db.transaction()) {
        return true;
    }
    *error = m_db.lastError().text();
    return false;
}

bool GalleryWriter::deleted(qint64 imageId, const QString &sha256, QString *error)
{
    if (!Collections::removing(m_db, imageId, &m_removals, error)) {
        return false;
    }
    QSqlQuery q(m_db);
    q.prepare("DELETE FROM images WHERE id = ? AND gallery_id = ?"); // image_tags: ON DELETE CASCADE
    q.addBindValue(imageId);
    q.addBindValue(m_galleryId);
    if (!q.exec()) {
        *error = q.lastError().text();
        return false;
    }
    m_goneContent << sha256;
    return true;
}

bool GalleryWriter::moved(qint64 imageId, const QString &oldPath, const QString &newPath, qint64 mtime, QString *error)
{
    QSqlQuery q(m_db);
    q.prepare("UPDATE images SET path = ? WHERE id = ? AND gallery_id = ?");
    q.addBindValue(QStringLiteral("\x01sync-move-%1").arg(imageId)); // never a real relative path
    q.addBindValue(imageId);
    q.addBindValue(m_galleryId);
    if (!q.exec()) {
        *error = q.lastError().text();
        return false;
    }
    m_moves.append({imageId, oldPath, newPath, mtime});
    return true;
}

bool GalleryWriter::replaced(qint64 imageId, qint64 size, qint64 mtime, const QString &sha256, const QString &oldSha256,
                             QString *error)
{
    QSqlQuery q(m_db);
    q.prepare("UPDATE images SET size = ?, mtime = ?, sha256 = ? WHERE id = ? AND gallery_id = ?");
    q.addBindValue(size);
    q.addBindValue(mtime);
    q.addBindValue(sha256);
    q.addBindValue(imageId);
    q.addBindValue(m_galleryId);
    if (!q.exec()) {
        *error = q.lastError().text();
        return false;
    }
    m_goneContent << oldSha256;
    return true;
}

void GalleryWriter::added(const QString &path, qint64 size, qint64 mtime, const QString &sha256)
{
    m_adds.append({path, size, mtime, sha256});
}

bool GalleryWriter::finish(QString *error)
{
    bool ok = true;
    for (const MovedRecord &move : std::as_const(m_moves)) {
        ok = Scanner::moveRecord(m_db, m_galleryId, move.imageId, move.oldPath, move.newPath, move.mtime, error);
        if (!ok) {
            break;
        }
        m_retagged << move.imageId;
    }
    for (qsizetype i = 0; ok && i < m_adds.size(); ++i) {
        const AddedFile &add = m_adds.at(i);
        const qint64 id = Scanner::addRecord(m_db, m_galleryId, add.path, add.size, add.mtime, add.sha256,
                                             m_addedAt, error);
        ok = id != 0;
        if (!ok) {
            break;
        }
        m_retagged << id;
    }
    QList<Collections::Move> moves = m_removals;
    if (!ok || !Collections::retag(m_db, m_retagged, &moves, error) || !Db::deleteUnusedTags(m_db, m_galleryId, error)
        || !Collections::sync(m_db, m_galleryId, moves, error)) {
        m_db.rollback();
        return false;
    }
    if (!m_db.commit()) {
        *error = m_db.lastError().text();
        m_db.rollback();
        return false;
    }
    ThumbCache::removeUnused(m_db, m_goneContent);
    return true;
}

} // namespace FolderSync::detail
