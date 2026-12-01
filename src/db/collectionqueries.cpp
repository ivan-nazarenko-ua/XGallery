#include "core/collections.h"
#include "db/database.h"
#include "db/detail.h"

#include <QHash>
#include <QSqlError>
#include <QSqlQuery>

// Collection properties: cover, name, rating.

namespace Db {

using namespace detail;

bool isCollectionCover(qint64 galleryId, qint64 imageId)
{
    QSqlQuery q(mainDb());
    q.prepare("SELECT 1 FROM collections c JOIN images i ON i.gallery_id = c.gallery_id AND i.vpath_hash = c.vpath_hash "
              "WHERE i.id = ? AND i.gallery_id = ? AND c.cover_image_id = i.id");
    q.addBindValue(imageId);
    q.addBindValue(galleryId);
    return exec(q) && q.next();
}

qint64 collectionOfImage(qint64 galleryId, qint64 imageId)
{
    QSqlQuery q(mainDb());
    q.prepare("SELECT c.id FROM collections c JOIN images i ON i.gallery_id = c.gallery_id AND i.vpath_hash = c.vpath_hash "
              "WHERE i.id = ? AND i.gallery_id = ?");
    q.addBindValue(imageId);
    q.addBindValue(galleryId);
    return exec(q) && q.next() ? q.value(0).toLongLong() : 0;
}

bool setCollectionCover(qint64 galleryId, qint64 imageId)
{
    QSqlQuery q(mainDb());
    q.prepare("UPDATE collections SET cover_image_id = ? WHERE gallery_id = ? AND vpath_hash = "
              "(SELECT vpath_hash FROM images WHERE id = ? AND gallery_id = ?)");
    q.addBindValue(imageId);
    q.addBindValue(galleryId);
    q.addBindValue(imageId);
    q.addBindValue(galleryId);
    return exec(q);
}

bool updateCollection(qint64 galleryId, qint64 collectionId, const QString &name, bool nameManual, int rating)
{
    const CollectionRecord before = collection(galleryId, collectionId);
    rating = qBound(Collections::MinRating, rating, Collections::MaxRating);
    QSqlDatabase db = mainDb();
    if (!db.transaction()) {
        lastErrorText() = db.lastError().text();
        return false;
    }
    QSqlQuery q(db);
    q.prepare("UPDATE collections SET name = ?, name_key = ?, name_manual = ?, rating = ? WHERE id = ? AND gallery_id = ?");
    q.addBindValue(name.isNull() ? QStringLiteral("") : name);
    q.addBindValue(Collections::nameKey(name, before.virtualPath));
    q.addBindValue(nameManual ? 1 : 0);
    q.addBindValue(rating);
    q.addBindValue(collectionId);
    q.addBindValue(galleryId);
    bool ok = exec(q);
    if (ok && before.id != 0 && before.rating != rating) {
        q.prepare("SELECT vpath_hash FROM collections WHERE id = ?");
        q.addBindValue(collectionId);
        ok = exec(q) && q.next();
        const QByteArray hash = ok ? q.value(0).toByteArray() : QByteArray();
        q.finish();
        ok = ok && Collections::touch(db, galleryId, {hash}, &lastErrorText());
    }
    if (ok && db.commit()) {
        return true;
    }
    if (ok) {
        lastErrorText() = db.lastError().text();
    }
    db.rollback();
    return false;
}

int renameCollections(qint64 galleryId, bool onlyAutomatic)
{
    QSqlDatabase db = mainDb();
    if (!db.transaction()) {
        lastErrorText() = db.lastError().text();
        return -1;
    }
    int renamed = 0;
    const bool ok = [&] {
        QHash<QString, int> ranks;
        if (!Collections::groupRanks(db, galleryId, &ranks, &lastErrorText())) {
            return false;
        }
        struct Row
        {
            qint64 id;
            QString name;
            QString virtualPath;
            bool manual;
        };
        QList<Row> rows;
        QSqlQuery q(db);
        q.prepare("SELECT c.id, c.name, (SELECT i.vpath FROM images i WHERE i.gallery_id = c.gallery_id "
                  "AND i.vpath_hash = c.vpath_hash LIMIT 1), c.name_manual FROM collections c WHERE c.gallery_id = ?");
        q.addBindValue(galleryId);
        if (!exec(q)) {
            return false;
        }
        while (q.next()) {
            rows.append({q.value(0).toLongLong(), q.value(1).toString(), q.value(2).toString(), q.value(3).toBool()});
        }
        q.finish();

        q.prepare("UPDATE collections SET name = ?, name_key = ?, name_manual = 0 WHERE id = ?");
        for (const Row &row : std::as_const(rows)) {
            if (onlyAutomatic && row.manual) {
                continue;
            }
            const QString name = Collections::defaultName(row.virtualPath, ranks);
            if (name == row.name && !row.manual) {
                continue; // already so
            }
            q.addBindValue(name);
            q.addBindValue(Collections::nameKey(name, row.virtualPath));
            q.addBindValue(row.id);
            if (!exec(q)) {
                return false;
            }
            if (name != row.name) {
                ++renamed;
            }
        }
        return true;
    }();
    if (ok && db.commit()) {
        return renamed;
    }
    if (ok) {
        lastErrorText() = db.lastError().text();
    }
    db.rollback();
    return -1;
}

} // namespace Db
