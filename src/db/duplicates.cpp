#include "db/database.h"
#include "db/detail.h"

#include <QSqlError>
#include <QSqlQuery>

// Duplicate files and the ones the user chose to ignore.

namespace Db {

using namespace detail;

QList<DuplicateGroup> findDuplicates(qint64 galleryId)
{
    QList<DuplicateGroup> groups;
    QSqlQuery q(mainDb());
    q.prepare("SELECT i.sha256, i.size, i.id, i.path, i.vpath, c.name, "
              " EXISTS(SELECT 1 FROM ignored_duplicates d WHERE d.gallery_id = i.gallery_id "
              "        AND d.path = i.path AND d.sha256 = i.sha256) FROM images i "
              "LEFT JOIN collections c ON c.gallery_id = i.gallery_id AND c.vpath_hash = i.vpath_hash "
              "WHERE i.gallery_id = ? AND i.sha256 IN ("
              " SELECT sha256 FROM images WHERE gallery_id = ? GROUP BY sha256 HAVING COUNT(*) > 1) "
              "ORDER BY i.sha256");
    q.addBindValue(galleryId);
    q.addBindValue(galleryId);
    if (!exec(q)) {
        return groups;
    }
    while (q.next()) {
        const QString hash = q.value(0).toString();
        if (groups.isEmpty() || groups.last().sha256 != hash) {
            groups.append({hash, q.value(1).toLongLong(), {}});
        }
        groups.last().files.append({{q.value(2).toLongLong(), q.value(3).toString(), groups.last().size, hash},
                                    q.value(4).toString(),
                                    q.value(5).toString(),
                                    q.value(6).toBool()});
    }
    return groups;
}

bool setDuplicatesIgnored(qint64 galleryId, const QList<ImageRecord> &files, bool ignored)
{
    QSqlDatabase db = mainDb();
    if (!db.transaction()) {
        lastErrorText() = db.lastError().text();
        return false;
    }
    bool ok = true;
    {
        QSqlQuery q(db);
        q.prepare(ignored ? "INSERT OR IGNORE INTO ignored_duplicates(gallery_id, path, sha256) VALUES(?, ?, ?)"
                          : "DELETE FROM ignored_duplicates WHERE gallery_id = ? AND path = ? AND sha256 = ?");
        for (const ImageRecord &file : files) {
            q.addBindValue(galleryId);
            q.addBindValue(file.relativePath);
            q.addBindValue(file.sha256);
            ok = exec(q);
            if (!ok) {
                break;
            }
        }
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

bool pruneIgnoredDuplicates(qint64 galleryId)
{
    QSqlQuery q(mainDb());
    q.prepare("DELETE FROM ignored_duplicates WHERE gallery_id = ? AND NOT EXISTS("
              " SELECT 1 FROM images i WHERE i.gallery_id = ignored_duplicates.gallery_id "
              " AND i.path = ignored_duplicates.path AND i.sha256 = ignored_duplicates.sha256)");
    q.addBindValue(galleryId);
    return exec(q);
}

} // namespace Db
