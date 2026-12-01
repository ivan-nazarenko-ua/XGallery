#include "core/collections.h"
#include "core/freespace.h"
#include "db/database.h"
#include "scan/scanner.h"
#include "scan/scannerdetail.h"
#include "scan/tagwriter.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QSqlError>
#include <QSqlQuery>
#include <QThread>
#include <QTimeZone>

// Import: files copied into the gallery and recorded at once; export of single files.

namespace Scanner {

using namespace detail;

namespace {

ImportStats doImport(QPromise<ImportStats> &promise, QSqlDatabase &db, qint64 galleryId,
                     const QString &rootFolder, const QList<ImportItem> &items, const std::atomic_bool *stop)
{
    ImportStats stats;
    const QDir root(rootFolder);
    if (!root.exists()) {
        stats.error = QCoreApplication::translate("Scanner", "Папка галереї не існує: %1").arg(rootFolder);
        return stats;
    }

    // Content already in the gallery.
    QSet<QString> knownContent;
    {
        QSqlQuery q(db);
        q.prepare("SELECT sha256, size FROM images WHERE gallery_id = ?");
        q.addBindValue(galleryId);
        if (!q.exec()) {
            stats.error = q.lastError().text();
            return stats;
        }
        while (q.next()) {
            knownContent.insert(contentKey(q.value(0).toString(), q.value(1).toLongLong()));
        }
    }

    if (!db.transaction()) {
        stats.error = db.lastError().text();
        return stats;
    }
    QSqlQuery insert(db);
    // One timestamp for the whole run, so "newest first" keeps a batch together.
    const qint64 addedAt = QDateTime::currentSecsSinceEpoch();
    insert.prepare("INSERT INTO images(gallery_id, path, name, size, mtime, sha256, added_at, updated_at) "
                   "VALUES(?, ?, ?, ?, ?, ?, ?, ?)");
    TagWriter tagWriter(db, galleryId);
    QList<Collections::Move> moves;

    promise.setProgressRange(0, int(items.size()));
    for (int i = 0; i < items.size(); ++i) {
        if (promise.isCanceled()) {
            break;
        }
        if (stop && *stop) {
            stats.stopped = true; // what was copied so far is committed below
            break;
        }
        const ImportItem &item = items.at(i);
        const QFileInfo source(item.source);
        promise.setProgressValueAndText(
            i, QCoreApplication::translate("Scanner", "Копіюю %1 з %2\n%3").arg(i + 1).arg(items.size())
                   .arg(source.fileName()));

        if (Scanner::isIgnoredFile(item.source)) {
            ++stats.ignored;
            continue;
        }
        const auto failed = [&stats, &item](const QString &reason) {
            stats.failed << QDir::toNativeSeparators(item.source) + QStringLiteral(" — ") + reason;
        };
        const QString hash = sha256Of(item.source);
        if (hash.isEmpty()) {
            failed(QCoreApplication::translate("Scanner", "не вдалося прочитати"));
            continue;
        }
        const QString key = contentKey(hash, source.size());
        if (!item.keepDuplicate && knownContent.contains(key)) {
            ++stats.duplicates;
            continue;
        }

        // targetDir must stay inside the gallery: relative, no "..", no drive. Reserved
        // Windows names get a '_' (safeFolderName).
        bool inside = !QDir::isAbsolutePath(item.targetDir);
        QStringList segments;
        for (const QString &segment : QDir::cleanPath(item.targetDir).split('/', Qt::SkipEmptyParts)) {
            if (segment == ".") {
                continue;
            }
            if (segment == ".." || segment.contains(':') || segment.contains('\\')) {
                inside = false;
                break;
            }
            segments << safeFolderName(segment);
        }
        const QString targetDir = segments.join('/');
        if (!inside) {
            failed(QCoreApplication::translate("Scanner", "папка призначення поза галереєю"));
            continue;
        }
        if (!root.mkpath(targetDir.isEmpty() ? "." : targetDir)) {
            failed(QCoreApplication::translate("Scanner", "не вдалося створити папку"));
            continue;
        }
        const QDir dir(root.filePath(targetDir));

        // Same name already there: maybe it's this very file, just not scanned yet.
        const QString fileName = item.targetName.isEmpty() ? source.fileName() : item.targetName;
        const QString existing = dir.filePath(fileName);
        if (!item.keepDuplicate && QFileInfo(existing).size() == source.size() && QFileInfo::exists(existing)
            && sha256Of(existing) == hash) {
            knownContent.insert(key);
            ++stats.duplicates;
            continue;
        }

        // The database's own room (owner's rule): the copy and its record must leave the reserve free.
        if (!FreeSpace::keepsDbReserve(dir.path(), source.size(), true)) {
            stats.reserveReached = true;
            break;
        }
        const QString name = freeFileName(dir, fileName);
        const QString target = dir.filePath(name);
        QFile sourceFile(item.source);
        if (!sourceFile.copy(target)) {
            const QString reason = sourceFile.errorString();
            QFile::remove(target); // a part copied so far (the name was free before): its room counts below
            // No room for it: neither for the files after it. Stop; what is copied gets recorded.
            if (FreeSpace::isOutOfSpace(dir.path(), source.size())) {
                failed(QCoreApplication::translate("Scanner", "на диску галереї закінчилося місце"));
                stats.outOfSpace = true;
                break;
            }
            failed(reason);
            continue;
        }
        knownContent.insert(key); // the same content later in this batch is a duplicate

        const QFileInfo copied(target);
        const QString relative = root.relativeFilePath(target);
        insert.addBindValue(galleryId);
        insert.addBindValue(relative);
        insert.addBindValue(name);
        insert.addBindValue(copied.size());
        insert.addBindValue(copied.lastModified(QTimeZone::UTC).toMSecsSinceEpoch());
        insert.addBindValue(hash);
        insert.addBindValue(addedAt);
        insert.addBindValue(addedAt); // updated_at: new = just changed
        QString error;
        const bool inserted = insert.exec();
        const qint64 newId = inserted ? insert.lastInsertId().toLongLong() : 0;
        QStringList tags = item.folderTags ? tagsFromRelativePath(relative) : QStringList();
        for (const QString &tag : item.tags) {
            const QString normalized = Db::normalizeTag(tag);
            if (!normalized.isEmpty() && !tags.contains(normalized)) {
                tags << normalized;
            }
        }
        if (!inserted || !tagWriter.addTags(newId, tags, &error)
            || !Collections::retag(db, {newId}, &moves, &error)) {
            stats.error = error.isEmpty() ? insert.lastError().text() : error;
            db.rollback();
            stats.error = QCoreApplication::translate("Scanner", "Файли скопійовано, але записати їх у базу не вдалося "
                                                                "(зроби рескан):\n%1").arg(stats.error);
            return stats;
        }
        ++stats.copied;
    }

    QString error;
    if (!Collections::sync(db, galleryId, moves, &error)) {
        db.rollback();
        stats.error = QCoreApplication::translate("Scanner", "Файли скопійовано, але записати їх у базу не вдалося "
                                                            "(зроби рескан):\n%1").arg(error);
        return stats;
    }
    if (!db.commit()) {
        stats.error = QCoreApplication::translate("Scanner", "Файли скопійовано, але записати їх у базу не вдалося "
                                                            "(зроби рескан):\n%1").arg(db.lastError().text());
        db.rollback();
    }
    return stats;
}

} // namespace

void importFiles(QPromise<ImportStats> &promise, qint64 galleryId, const QString &rootFolder,
                 const QList<ImportItem> &items, const std::atomic_bool *stop)
{
    const QString connection = QStringLiteral("xgallery_import_%1")
                                   .arg(quintptr(QThread::currentThreadId()));
    ImportStats stats;
    {
        QSqlDatabase db = Db::open(connection);
        if (!db.isOpen()) {
            stats.error = Db::lastError();
        } else {
            stats = doImport(promise, db, galleryId, rootFolder, items, stop);
        }
    }
    Db::close(connection);
    promise.addResult(stats);
}

std::optional<QString> folderInGallery(const QString &rootFolder, const QString &folder)
{
    const auto resolved = [](const QString &path) {
        const QFileInfo fi(path);
        const QString canonical = fi.canonicalFilePath();
        return canonical.isEmpty() ? fi.absoluteFilePath() : canonical;
    };
    const QString relative = QDir(resolved(rootFolder)).relativeFilePath(resolved(folder));
    if (relative == "." || relative.isEmpty()) {
        return QString();
    }
    if (relative == ".." || relative.startsWith("../") || QDir::isAbsolutePath(relative)) {
        return std::nullopt; // above the root, or on another drive
    }
    return relative;
}

bool exportCopy(const QString &source, const QString &destination)
{
    const QFileInfo target(destination);
    const QDir dir = target.absoluteDir();
    const QString temporary = dir.filePath(freeFileName(dir, target.fileName() + ".part"));
    if (!QFile::copy(source, temporary)) {
        return false;
    }
    if ((QFileInfo::exists(destination) && !QFile::remove(destination))
        || !QFile::rename(temporary, destination)) {
        QFile::remove(temporary);
        return false;
    }
    return true;
}

} // namespace Scanner
