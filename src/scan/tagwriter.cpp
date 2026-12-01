#include "scan/tagwriter.h"

#include <QSqlError>

namespace Scanner::detail {

TagWriter::TagWriter(const QSqlDatabase &db, qint64 galleryId)
    : m_galleryId(galleryId)
    , m_insertTag(db)
    , m_selectTag(db)
    , m_link(db)
{
    m_insertTag.prepare("INSERT OR IGNORE INTO tags(gallery_id, name) VALUES(?, ?)");
    m_selectTag.prepare("SELECT id FROM tags WHERE gallery_id = ? AND name = ?");
    m_link.prepare("INSERT OR IGNORE INTO image_tags(image_id, tag_id) VALUES(?, ?)");
}

bool TagWriter::addTags(qint64 imageId, const QStringList &tags, QString *error)
{
    for (const QString &tag : tags) {
        const qint64 tagId = tagIdFor(tag, error);
        if (tagId < 0) {
            return false;
        }
        m_link.addBindValue(imageId);
        m_link.addBindValue(tagId);
        if (!m_link.exec()) {
            return fail(m_link, error);
        }
    }
    return true;
}

qint64 TagWriter::tagIdFor(const QString &tag, QString *error)
{
    const auto it = m_cache.constFind(tag);
    if (it != m_cache.constEnd()) {
        return *it;
    }
    m_insertTag.addBindValue(m_galleryId);
    m_insertTag.addBindValue(tag);
    if (!m_insertTag.exec()) {
        fail(m_insertTag, error);
        return -1;
    }
    m_selectTag.addBindValue(m_galleryId);
    m_selectTag.addBindValue(tag);
    if (!m_selectTag.exec() || !m_selectTag.next()) {
        fail(m_selectTag, error);
        return -1;
    }
    const qint64 id = m_selectTag.value(0).toLongLong();
    m_selectTag.finish();
    m_cache.insert(tag, id);
    return id;
}

bool TagWriter::fail(const QSqlQuery &q, QString *error)
{
    *error = q.lastError().text();
    return false;
}

} // namespace Scanner::detail
