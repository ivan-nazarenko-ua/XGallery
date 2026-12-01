#include "core/collections.h"
#include "db/database.h"
#include "db/detail.h"
#include "db/migrations.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QStorageInfo>

// Connections, program-wide and per-gallery settings, repair at start.

namespace Db {

using namespace detail;

namespace {

// Creates or migrates the schema of a freshly opened connection.
bool ensureSchema(QSqlDatabase &db)
{
    QString error;
    if (Migrations::run(db, &error)) {
        return true;
    }
    lastErrorText() = error;
    return false;
}

} // namespace

QString databasePath()
{
    // Decided once per run so every connection (incl. worker threads) uses the same file.
    static const QString path = [] {
        const QString fileName = QStringLiteral("xgallery.sqlite");

        // Portable mode: a DB lying next to the exe wins (e.g. the program runs from a USB stick).
        const QString portable = QDir(QCoreApplication::applicationDirPath()).filePath(fileName);
        if (QFileInfo(portable).isFile()) {
            return portable;
        }

        const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
        QDir().mkpath(dir);
        return QDir(dir).filePath(fileName);
    }();
    return path;
}

bool isPortable()
{
    return QFileInfo(databasePath()).absolutePath() == QFileInfo(QCoreApplication::applicationDirPath()).absoluteFilePath();
}

bool isOnProgramDrive(const QString &folder)
{
    const QString programRoot = QStorageInfo(QCoreApplication::applicationDirPath()).rootPath();
    const QString folderRoot = QStorageInfo(folder).rootPath();
    return !folderRoot.isEmpty() && folderRoot.compare(programRoot, Qt::CaseInsensitive) == 0;
}

QString programDrive()
{
    return QDir::toNativeSeparators(QStorageInfo(QCoreApplication::applicationDirPath()).rootPath());
}

QSqlDatabase open(const QString &connectionName)
{
    if (QSqlDatabase::contains(connectionName)) {
        QSqlDatabase db = QSqlDatabase::database(connectionName);
        if (db.isOpen()) {
            return db;
        }
    }

    QSqlDatabase db = QSqlDatabase::addDatabase("QSQLITE", connectionName);
    db.setDatabaseName(databasePath());
    db.setConnectOptions("QSQLITE_BUSY_TIMEOUT=10000");
    if (!db.open()) {
        lastErrorText() = db.lastError().text();
        return db;
    }
    if (!ensureSchema(db)) {
        db.close();
    }
    return db;
}

void close(const QString &connectionName)
{
    {
        QSqlDatabase db = QSqlDatabase::database(connectionName, false);
        if (db.isValid()) {
            db.close();
        }
    }
    QSqlDatabase::removeDatabase(connectionName);
}

QString lastError()
{
    return lastErrorText();
}

QString setting(const QString &key, const QString &defaultValue)
{
    QSqlQuery q(mainDb());
    q.prepare("SELECT value FROM settings WHERE key = ?");
    q.addBindValue(key);
    if (q.exec() && q.next()) {
        return q.value(0).toString();
    }
    return defaultValue;
}

bool setSetting(const QString &key, const QString &value)
{
    QSqlQuery q(mainDb());
    q.prepare("INSERT INTO settings(key, value) VALUES(?, ?) "
              "ON CONFLICT(key) DO UPDATE SET value = excluded.value");
    q.addBindValue(key);
    q.addBindValue(value);
    return exec(q);
}

bool repairCollections()
{
    QSqlDatabase db = mainDb();
    {
        // Files an older version added (it doesn't know updated_at: 0) changed when they were added.
        QSqlQuery q(db);
        if (!q.exec("UPDATE images SET updated_at = added_at WHERE updated_at < added_at")) {
            lastErrorText() = q.lastError().text();
            return false;
        }
    }
    QHash<qint64, QList<qint64>> unplaced; // gallery -> files without a virtual path
    QSet<qint64> galleries;
    {
        QSqlQuery q(db);
        if (!q.exec("SELECT gallery_id, id FROM images WHERE vpath_hash IS NULL")) {
            lastErrorText() = q.lastError().text();
            return false;
        }
        while (q.next()) {
            unplaced[q.value(0).toLongLong()] << q.value(1).toLongLong();
            galleries.insert(q.value(0).toLongLong());
        }
        // Collections whose files were all deleted or moved away.
        if (!q.exec("SELECT DISTINCT c.gallery_id FROM collections c WHERE NOT EXISTS ("
                    " SELECT 1 FROM images i WHERE i.gallery_id = c.gallery_id AND i.vpath_hash = c.vpath_hash)")) {
            lastErrorText() = q.lastError().text();
            return false;
        }
        while (q.next()) {
            galleries.insert(q.value(0).toLongLong());
        }
    }
    if (galleries.isEmpty()) {
        return true;
    }

    if (!db.transaction()) {
        lastErrorText() = db.lastError().text();
        return false;
    }
    bool ok = true;
    for (const qint64 galleryId : std::as_const(galleries)) {
        QList<Collections::Move> moves;
        ok = Collections::retag(db, unplaced.value(galleryId), &moves, &lastErrorText())
             && Collections::sync(db, galleryId, moves, &lastErrorText());
        if (!ok) {
            break;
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

QString gallerySetting(qint64 galleryId, const QString &key, const QString &defaultValue)
{
    QSqlQuery q(mainDb());
    q.prepare("SELECT value FROM gallery_settings WHERE gallery_id = ? AND key = ?");
    q.addBindValue(galleryId);
    q.addBindValue(key);
    if (q.exec() && q.next()) {
        return q.value(0).toString();
    }
    return defaultValue;
}

bool setGallerySetting(qint64 galleryId, const QString &key, const QString &value)
{
    QSqlQuery q(mainDb());
    q.prepare("INSERT INTO gallery_settings(gallery_id, key, value) VALUES(?, ?, ?) "
              "ON CONFLICT(gallery_id, key) DO UPDATE SET value = excluded.value");
    q.addBindValue(galleryId);
    q.addBindValue(key);
    q.addBindValue(value);
    return exec(q);
}

} // namespace Db
