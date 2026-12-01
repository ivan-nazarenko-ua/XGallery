#include "core/thumbcache.h"
#include "db/database.h"
#include "db/detail.h"

#include <QCoreApplication>
#include <QDir>
#include <QSqlQuery>

// Galleries: list, create, update, delete; portable roots.

namespace Db {

using namespace detail;

// In portable mode the root is stored relative to the exe folder, so the gallery survives the
// USB stick getting another drive letter. In memory Gallery::rootFolder is always absolute.
static QString storedRoot(const QString &absoluteRoot)
{
    if (!isPortable() || !isOnProgramDrive(absoluteRoot)) {
        return absoluteRoot;
    }
    return QDir(QCoreApplication::applicationDirPath()).relativeFilePath(absoluteRoot);
}

static QString resolvedRoot(const QString &stored)
{
    if (stored.isEmpty() || !QDir::isRelativePath(stored)) {
        return stored;
    }
    return QDir::cleanPath(QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(stored));
}

bool makeRootsPortable()
{
    if (!isPortable()) {
        return true;
    }
    QList<QPair<qint64, QString>> toFix;
    QSqlQuery q(mainDb());
    if (!exec(q, "SELECT id, root FROM galleries")) {
        return false;
    }
    while (q.next()) {
        const QString root = q.value(1).toString();
        if (!QDir::isRelativePath(root) && isOnProgramDrive(root)) {
            toFix.append({q.value(0).toLongLong(), storedRoot(root)});
        }
    }
    q.finish();
    q.prepare("UPDATE galleries SET root = ? WHERE id = ?");
    for (const auto &fix : std::as_const(toFix)) {
        q.addBindValue(fix.second);
        q.addBindValue(fix.first);
        if (!exec(q)) {
            return false;
        }
    }
    return true;
}

QList<Gallery> galleries()
{
    QList<Gallery> result;
    QSqlQuery q(mainDb());
    if (exec(q, "SELECT id, name, root, allow_upscale, show_hidden_tags FROM galleries ORDER BY name COLLATE NOCASE")) {
        while (q.next()) {
            result.append({q.value(0).toLongLong(), q.value(1).toString(), resolvedRoot(q.value(2).toString()),
                           q.value(3).toBool(), q.value(4).toBool()});
        }
    }
    return result;
}

qint64 createGallery(const Gallery &gallery)
{
    QSqlQuery q(mainDb());
    q.prepare("INSERT INTO galleries(name, root, allow_upscale, show_hidden_tags) VALUES(?, ?, ?, ?)");
    q.addBindValue(gallery.name);
    q.addBindValue(storedRoot(gallery.rootFolder));
    q.addBindValue(gallery.allowUpscale ? 1 : 0);
    q.addBindValue(gallery.showHiddenTags ? 1 : 0);
    if (!exec(q)) {
        return 0;
    }
    return q.lastInsertId().toLongLong();
}

bool updateGallery(const Gallery &gallery)
{
    QSqlQuery q(mainDb());
    q.prepare("UPDATE galleries SET name = ?, root = ?, allow_upscale = ?, show_hidden_tags = ? WHERE id = ?");
    q.addBindValue(gallery.name);
    q.addBindValue(storedRoot(gallery.rootFolder));
    q.addBindValue(gallery.allowUpscale ? 1 : 0);
    q.addBindValue(gallery.showHiddenTags ? 1 : 0);
    q.addBindValue(gallery.id);
    return exec(q);
}

bool setShowHiddenTags(qint64 galleryId, bool show)
{
    QSqlQuery q(mainDb());
    q.prepare("UPDATE galleries SET show_hidden_tags = ? WHERE id = ?");
    q.addBindValue(show ? 1 : 0);
    q.addBindValue(galleryId);
    return exec(q);
}

bool deleteGallery(const QSqlDatabase &db, qint64 galleryId)
{
    QStringList hashes;
    QSqlQuery q(db);
    q.prepare("SELECT DISTINCT sha256 FROM images WHERE gallery_id = ?");
    q.addBindValue(galleryId);
    if (!exec(q)) {
        return false;
    }
    while (q.next()) {
        hashes << q.value(0).toString();
    }
    q.finish();

    // images, tags, image_tags and collections go away via ON DELETE CASCADE.
    q.prepare("DELETE FROM galleries WHERE id = ?");
    q.addBindValue(galleryId);
    if (!exec(q)) {
        return false;
    }
    ThumbCache::removeUnused(db, hashes);
    return true;
}

} // namespace Db
