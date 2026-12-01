#include "db/database.h"
#include "db/detail.h"

#include <QSqlQuery>
#include <QVariant>

// Tag searches: files, collections, the tags of a result.

namespace Db {

using namespace detail;

// WHERE clause (on "images i") and its bind values for a tag search; shared by the search
// itself and by the list of tags occurring in its results.
static QString searchFilter(qint64 galleryId, const TagQuery &query, QVariantList *binds)
{
    const QStringList inc = normalized(query.include);
    QStringList exc = normalized(query.exclude);
    const bool onlyUntagged = query.onlyUntagged;
    bool skipUntagged = query.skipUntagged;
    const bool exactTags = query.exact;
    if (exactTags) {
        exc.clear(); // "exactly these tags" already rules everything else out
        skipUntagged = false;
    }

    // Tag ids are unique per gallery, so filtering tags by gallery_id is enough inside the subqueries.
    QStringList where{"i.gallery_id = ?"};
    *binds = {galleryId};
    if (onlyUntagged) {
        where << "NOT EXISTS (SELECT 1 FROM image_tags it WHERE it.image_id = i.id)";
    }
    if (skipUntagged) {
        where << "EXISTS (SELECT 1 FROM image_tags it WHERE it.image_id = i.id)";
    }
    if (!inc.isEmpty()) {
        where << QString("i.id IN (SELECT it.image_id FROM image_tags it "
                         "JOIN tags t ON t.id = it.tag_id WHERE t.gallery_id = ? AND t.name IN (%1) "
                         "GROUP BY it.image_id HAVING COUNT(DISTINCT t.id) = %2)")
                     .arg(placeholders(inc.size()))
                     .arg(inc.size());
        *binds << galleryId;
        for (const QString &t : inc) {
            *binds << t;
        }
    }
    // Exact mode: having all the wanted tags and exactly that many tags means no others.
    // (Empty include list = images without tags.)
    if (exactTags) {
        where << QString("(SELECT COUNT(*) FROM image_tags it WHERE it.image_id = i.id) = %1").arg(inc.size());
    }
    if (query.collectionId != 0) {
        where << "i.vpath_hash = (SELECT c.vpath_hash FROM collections c WHERE c.id = ? AND c.gallery_id = ?)";
        *binds << query.collectionId << galleryId;
    }
    if (query.skipHidden) {
        where << "NOT EXISTS (SELECT 1 FROM image_tags it JOIN tags t ON t.id = it.tag_id "
                 "WHERE it.image_id = i.id AND t.hidden <> 0)";
    }
    if (!exc.isEmpty()) {
        where << QString("i.id NOT IN (SELECT it.image_id FROM image_tags it "
                         "JOIN tags t ON t.id = it.tag_id WHERE t.gallery_id = ? AND t.name IN (%1))")
                     .arg(placeholders(exc.size()));
        *binds << galleryId;
        for (const QString &t : exc) {
            *binds << t;
        }
    }
    return " WHERE " + where.join(" AND ");
}

// The files' collection rows, for sorting on their rating and name ("ic").
static const char *CollectionJoin =
    " LEFT JOIN collections ic ON ic.gallery_id = i.gallery_id AND ic.vpath_hash = i.vpath_hash";

// ORDER BY terms (on "images i" + CollectionJoin) of a sort order. Classic: the collection's rating
// (higher first), the name it is shown with, its virtual path; file name and id always last.
static QString orderTerms(SortOrder order)
{
    QString firstKey;
    switch (order) {
    case SortOrder::Classic:
        break;
    case SortOrder::NewestFirst:
        firstKey = "i.added_at DESC, ";
        break;
    case SortOrder::LargestFirst:
        firstKey = "i.size DESC, ";
        break;
    case SortOrder::UpdatedFirst:
        firstKey = "i.updated_at DESC, ";
        break;
    }
    return firstKey + "ic.rating DESC, ic.name_key, i.vpath_key, i.name COLLATE NOCASE, i.id";
}

QStringList tagsOfSearch(qint64 galleryId, const TagQuery &query)
{
    QVariantList binds;
    const QString whereSql = searchFilter(galleryId, query, &binds);
    QStringList tags;
    QSqlQuery q(mainDb());
    q.prepare("SELECT DISTINCT t.name FROM tags t JOIN image_tags it ON it.tag_id = t.id "
              "WHERE it.image_id IN (SELECT i.id FROM images i" + whereSql + ") "
              "ORDER BY t.name COLLATE NOCASE");
    for (const QVariant &v : binds) {
        q.addBindValue(v);
    }
    if (exec(q)) {
        while (q.next()) {
            tags << q.value(0).toString();
        }
    }
    return tags;
}

QList<ImageRecord> searchImages(qint64 galleryId, const TagQuery &query,
                                int offset, int limit, int *totalCount, SortOrder order)
{
    QVariantList binds;
    const QString whereSql = searchFilter(galleryId, query, &binds);

    QSqlDatabase db = mainDb();

    if (totalCount) {
        *totalCount = 0;
        QSqlQuery cq(db);
        cq.prepare("SELECT COUNT(*) FROM images i" + whereSql);
        for (const QVariant &v : binds) {
            cq.addBindValue(v);
        }
        if (exec(cq) && cq.next()) {
            *totalCount = cq.value(0).toInt();
        }
    }

    QList<ImageRecord> result;
    QSqlQuery q(db);
    q.prepare("SELECT i.id, i.path, i.size, i.sha256 FROM images i" + QString(CollectionJoin) + whereSql + " ORDER BY " + orderTerms(order)
              + " LIMIT ? OFFSET ?");
    for (const QVariant &v : binds) {
        q.addBindValue(v);
    }
    q.addBindValue(limit);
    q.addBindValue(offset);
    if (!exec(q)) {
        return result;
    }
    while (q.next()) {
        result.append({q.value(0).toLongLong(), q.value(1).toString(), q.value(2).toLongLong(), q.value(3).toString()});
    }
    return result;
}

// Id, name, rating, virtual path and the cover's path (or the first file's) of collection "c".
static const char *CollectionColumns =
    "c.id, c.name, c.rating, "
    "(SELECT i.vpath FROM images i WHERE i.gallery_id = c.gallery_id AND i.vpath_hash = c.vpath_hash LIMIT 1), "
    "COALESCE((SELECT i.path FROM images i WHERE i.id = c.cover_image_id), "
    " (SELECT i.path FROM images i WHERE i.gallery_id = c.gallery_id AND i.vpath_hash = c.vpath_hash "
    "  ORDER BY i.name COLLATE NOCASE, i.id LIMIT 1)), "
    "COALESCE((SELECT i.sha256 FROM images i WHERE i.id = c.cover_image_id), "
    " (SELECT i.sha256 FROM images i WHERE i.gallery_id = c.gallery_id AND i.vpath_hash = c.vpath_hash "
    "  ORDER BY i.name COLLATE NOCASE, i.id LIMIT 1)), "
    "c.name_manual";

// Columns after CollectionColumns: the file count.
static CollectionRecord collectionFrom(const QSqlQuery &q)
{
    return {q.value(0).toLongLong(), q.value(1).toString(), q.value(3).toString(), q.value(2).toInt(),
            q.value(4).toString(), q.value(7).toInt(), q.value(5).toString(), q.value(6).toBool()};
}

QList<CollectionRecord> searchCollections(qint64 galleryId, const TagQuery &query, int offset, int limit,
                                          int *totalCollections, int *totalFiles, SortOrder order)
{
    QVariantList binds;
    const QString whereSql = searchFilter(galleryId, query, &binds);
    QSqlDatabase db = mainDb();

    if (totalCollections || totalFiles) {
        QSqlQuery cq(db);
        cq.prepare("SELECT COUNT(DISTINCT i.vpath_hash), COUNT(*) FROM images i" + whereSql);
        for (const QVariant &v : binds) {
            cq.addBindValue(v);
        }
        const bool ok = exec(cq) && cq.next();
        if (totalCollections) {
            *totalCollections = ok ? cq.value(0).toInt() : 0;
        }
        if (totalFiles) {
            *totalFiles = ok ? cq.value(1).toInt() : 0;
        }
    }

    // Each found file gets its place in the search order; a collection comes where its first file does.
    QList<CollectionRecord> result;
    QSqlQuery q(db);
    q.prepare(QString("SELECT %1, f.files FROM ("
                      " SELECT r.vpath_hash, MIN(r.rn) AS first, COUNT(*) AS files FROM ("
                      "  SELECT i.vpath_hash, ROW_NUMBER() OVER (ORDER BY %2) AS rn FROM images i%3%4) r"
                      " GROUP BY r.vpath_hash) f "
                      "JOIN collections c ON c.gallery_id = ? AND c.vpath_hash = f.vpath_hash "
                      "ORDER BY f.first LIMIT ? OFFSET ?")
                  .arg(CollectionColumns, orderTerms(order), CollectionJoin, whereSql));
    for (const QVariant &v : binds) {
        q.addBindValue(v);
    }
    q.addBindValue(galleryId);
    q.addBindValue(limit);
    q.addBindValue(offset);
    if (!exec(q)) {
        return result;
    }
    while (q.next()) {
        result.append(collectionFrom(q));
    }
    return result;
}

CollectionRecord collection(qint64 galleryId, qint64 collectionId)
{
    QSqlQuery q(mainDb());
    q.prepare(QString("SELECT %1, f.files, f.created, f.updated FROM collections c, "
                      "(SELECT COUNT(*) AS files, MIN(i.added_at) AS created, MAX(i.updated_at) AS updated "
                      " FROM images i JOIN collections c2 ON c2.id = ? "
                      " WHERE i.gallery_id = c2.gallery_id AND i.vpath_hash = c2.vpath_hash) f "
                      "WHERE c.id = ? AND c.gallery_id = ?")
                  .arg(CollectionColumns));
    q.addBindValue(collectionId);
    q.addBindValue(collectionId);
    q.addBindValue(galleryId);
    if (!exec(q) || !q.next()) {
        return {};
    }
    CollectionRecord record = collectionFrom(q);
    record.createdAt = q.value(8).toLongLong();
    record.updatedAt = q.value(9).toLongLong();
    return record;
}

} // namespace Db
