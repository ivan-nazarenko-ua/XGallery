#include "core/collections.h"
#include "db/database.h"
#include "db/detail.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QSqlError>
#include <QSqlQuery>

// Tag spelling and the tags of a gallery: lists, rename, delete.

namespace Db {

using namespace detail;

namespace {

// Characters a tag must not have (see isValidTagName).
constexpr char16_t ForbiddenTagChars[] = {u',', u'<', u'>', u'/', u'\\'};

} // namespace

QString normalizeTag(const QString &tag)
{
    const QString t = QString(tag).replace(u'_', u' ').simplified();
    if (t.isEmpty()) {
        return t;
    }
    return t.left(1).toUpper() + t.mid(1).toLower();
}

bool isValidTagName(const QString &tag)
{
    for (const char16_t c : ForbiddenTagChars) {
        if (tag.contains(QChar(c))) {
            return false;
        }
    }
    return true;
}

QStringList tagsFromText(const QString &text)
{
    QStringList parts = text.split(QRegularExpression("[,\\r\\n]"), Qt::SkipEmptyParts);
    for (QString &part : parts) {
        for (const char16_t c : ForbiddenTagChars) {
            part.replace(QChar(c), QChar(u' '));
        }
    }
    return normalized(parts);
}

bool deleteUnusedTags(const QSqlDatabase &db, qint64 galleryId, QString *error)
{
    QSqlQuery q(db);
    q.prepare("DELETE FROM tags WHERE gallery_id = ? "
              "AND id NOT IN (SELECT DISTINCT tag_id FROM image_tags)");
    q.addBindValue(galleryId);
    if (q.exec()) {
        return true;
    }
    if (error) {
        *error = q.lastError().text();
    }
    return false;
}

QStringList allTags(qint64 galleryId)
{
    QStringList tags;
    QSqlQuery q(mainDb());
    q.prepare("SELECT name FROM tags WHERE gallery_id = ? ORDER BY name COLLATE NOCASE");
    q.addBindValue(galleryId);
    if (exec(q)) {
        while (q.next()) {
            tags << q.value(0).toString();
        }
    }
    return tags;
}

QHash<QString, int> tagCollectionCounts(qint64 galleryId)
{
    // All files of a collection have the same tags, so a tag's collections are the distinct
    // vpath_hash values of its files.
    QHash<QString, int> counts;
    QSqlQuery q(mainDb());
    q.prepare("SELECT t.name, COUNT(DISTINCT i.vpath_hash) FROM tags t"
              " JOIN image_tags it ON it.tag_id = t.id"
              " JOIN images i ON i.id = it.image_id"
              " WHERE t.gallery_id = ? GROUP BY t.id");
    q.addBindValue(galleryId);
    if (exec(q)) {
        while (q.next()) {
            counts.insert(q.value(0).toString(), q.value(1).toInt());
        }
    }
    return counts;
}

QStringList tagsForImage(qint64 imageId)
{
    QStringList tags;
    QSqlQuery q(mainDb());
    q.prepare("SELECT t.name FROM tags t JOIN image_tags it ON it.tag_id = t.id "
              "WHERE it.image_id = ? ORDER BY t.name COLLATE NOCASE");
    q.addBindValue(imageId);
    if (exec(q)) {
        while (q.next()) {
            tags << q.value(0).toString();
        }
    }
    return tags;
}

QStringList hiddenTags(qint64 galleryId)
{
    QStringList tags;
    QSqlQuery q(mainDb());
    q.prepare("SELECT name FROM tags WHERE gallery_id = ? AND hidden <> 0");
    q.addBindValue(galleryId);
    if (exec(q)) {
        while (q.next()) {
            tags << q.value(0).toString();
        }
    }
    return tags;
}

bool renameTag(qint64 galleryId, const QString &oldName, const QString &newName)
{
    QSqlDatabase db = mainDb();
    if (!db.transaction()) {
        lastErrorText() = db.lastError().text();
        return false;
    }
    const bool ok = [&] {
        QSqlQuery q(db);
        q.prepare("UPDATE tags SET name = ? WHERE gallery_id = ? AND name = ?");
        q.addBindValue(newName);
        q.addBindValue(galleryId);
        q.addBindValue(oldName);
        if (!exec(q)) {
            return false;
        }
        // Every file with this tag gets a new virtual path.
        QList<qint64> ids;
        q.prepare("SELECT it.image_id FROM image_tags it JOIN tags t ON t.id = it.tag_id "
                  "WHERE t.gallery_id = ? AND t.name = ?");
        q.addBindValue(galleryId);
        q.addBindValue(newName);
        if (!exec(q)) {
            return false;
        }
        while (q.next()) {
            ids << q.value(0).toLongLong();
        }
        q.finish();
        return Collections::update(db, galleryId, ids, &lastErrorText());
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

bool deleteTags(qint64 galleryId, const QStringList &names)
{
    if (names.isEmpty()) {
        return true;
    }
    QSqlDatabase db = mainDb();
    if (!db.transaction()) {
        lastErrorText() = db.lastError().text();
        return false;
    }

    const bool ok = [&] {
        QSet<qint64> ids; // an image with several of the tags needs one new virtual path
        QSqlQuery select(db), unlink(db);
        select.prepare("SELECT it.image_id FROM image_tags it JOIN tags t ON t.id = it.tag_id "
                       "WHERE t.gallery_id = ? AND t.name = ?");
        unlink.prepare("DELETE FROM image_tags WHERE tag_id IN "
                       "(SELECT id FROM tags WHERE gallery_id = ? AND name = ?)");
        for (const QString &name : names) {
            select.addBindValue(galleryId);
            select.addBindValue(name);
            if (!exec(select)) {
                return false;
            }
            while (select.next()) {
                ids.insert(select.value(0).toLongLong());
            }
            select.finish();
            unlink.addBindValue(galleryId);
            unlink.addBindValue(name);
            if (!exec(unlink)) {
                return false;
            }
        }
        if (!Collections::update(db, galleryId, ids.values(), &lastErrorText())) {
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

} // namespace Db
