#include "db/database.h"
#include "sync/foldersync.h"
#include "sync/progress.h"
#include "sync/syncdetail.h"

#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <QSqlError>
#include <QSqlQuery>
#include <QThread>

#include <algorithm>

// Comparing a folder with the gallery.

namespace FolderSync {

using namespace detail;

namespace {

Comparison doCompare(QPromise<Comparison> &promise, const QSqlDatabase &db, qint64 galleryId, const QString &folder,
                     Mode mode, Control *control)
{
    Comparison result;
    Progress progress(promise);

    QList<File> gallery;
    {
        QSqlQuery q(db);
        q.prepare("SELECT id, path, size, sha256 FROM images WHERE gallery_id = ? ORDER BY path");
        q.addBindValue(galleryId);
        if (!q.exec()) {
            result.error = q.lastError().text();
            return result;
        }
        while (q.next()) {
            gallery.append({q.value(1).toString(), q.value(2).toLongLong(), q.value(3).toString(),
                            q.value(0).toLongLong()});
        }
    }

    progress.indeterminate(tr("Читаю папку…"));
    QList<File> files;
    const QDir base(folder);
    const bool complete = Scanner::forEachFileInfo(folder, false, [&](const QFileInfo &info) {
        const QString path = info.absoluteFilePath();
        if (!Scanner::isIgnoredFile(path) && !isOwnTemporary(path)) {
            files.append({base.relativeFilePath(path), info.size()});
            if (files.size() % 200 == 0) {
                progress.indeterminate(tr("Читаю папку… знайдено файлів: %1").arg(files.size()));
            }
        }
        return !stopRequested(control);
    });
    if (!complete) {
        result.stopped = true;
        return result;
    }
    std::sort(files.begin(), files.end(), [](const File &a, const File &b) {
        return QString::compare(a.path, b.path, Qt::CaseInsensitive) < 0;
    });

    // The gallery file at the same path (case ignored) as each folder file.
    QHash<QString, int> galleryAt;
    for (int g = 0; g < gallery.size(); ++g) {
        if (!galleryAt.contains(pathKey(gallery[g].path))) {
            galleryAt.insert(pathKey(gallery[g].path), g);
        }
    }
    QList<int> pathMate(files.size(), -1);
    for (int f = 0; f < files.size(); ++f) {
        pathMate[f] = galleryAt.value(pathKey(files[f].path), -1);
    }
    QList<bool> galleryDone(gallery.size(), false);
    QList<bool> folderDone(files.size(), false);

    if (mode == Mode::Quick) {
        for (int f = 0; f < files.size(); ++f) {
            const int g = pathMate[f];
            if (g >= 0 && !galleryDone[g] && gallery[g].size == files[f].size) {
                galleryDone[g] = folderDone[f] = true;
                ++result.synced;
            }
        }
    }

    // Only a size some open gallery file has can be the same content.
    QSet<qint64> openSizes;
    for (int g = 0; g < gallery.size(); ++g) {
        if (!galleryDone[g]) {
            openSizes.insert(gallery[g].size);
        }
    }
    QList<int> toRead;
    qint64 bytes = 0;
    for (int f = 0; f < files.size(); ++f) {
        if (!folderDone[f] && openSizes.contains(files[f].size)) {
            toRead << f;
            bytes += files[f].size;
        }
    }
    progress.begin(bytes);
    for (int i = 0; i < toRead.size(); ++i) {
        File &file = files[toRead[i]];
        const QString text = tr("Перевіряю вміст: %1 з %2\n%3")
                                 .arg(QString::number(i + 1), QString::number(toRead.size()), shown(file.path));
        progress.show(text);
        bool stopped = false;
        file.sha256 = hashFile(base.filePath(file.path), progress, control, text, &stopped);
        if (stopped) {
            result.stopped = true;
            return result;
        }
        if (file.sha256.isEmpty()) {
            // Unknown content: this file and the gallery file at its path stay as they are.
            result.unreadable << file.path;
            folderDone[toRead[i]] = true;
            if (pathMate[toRead[i]] >= 0) {
                galleryDone[pathMate[toRead[i]]] = true;
            }
        }
    }

    // Same path, same content.
    for (int f = 0; f < files.size(); ++f) {
        const int g = pathMate[f];
        if (!folderDone[f] && g >= 0 && !galleryDone[g] && !files[f].sha256.isEmpty()
            && files[f].sha256 == gallery[g].sha256 && files[f].size == gallery[g].size) {
            galleryDone[g] = folderDone[f] = true;
            ++result.synced;
        }
    }

    // Same content at another path: moved. A file with the same name is the likelier partner.
    QHash<QString, QList<int>> openByContent;
    for (int g = 0; g < gallery.size(); ++g) {
        if (!galleryDone[g]) {
            openByContent[contentKey(gallery[g].sha256, gallery[g].size)] << g;
        }
    }
    for (int f = 0; f < files.size(); ++f) {
        if (folderDone[f] || files[f].sha256.isEmpty()) {
            continue;
        }
        const auto it = openByContent.find(contentKey(files[f].sha256, files[f].size));
        if (it == openByContent.end() || it->isEmpty()) {
            continue;
        }
        const QString name = nameOf(files[f].path);
        qsizetype pick = 0;
        for (qsizetype i = 0; i < it->size(); ++i) {
            if (nameOf(gallery[it->at(i)].path).compare(name, Qt::CaseInsensitive) == 0) {
                pick = i;
                break;
            }
        }
        const int g = it->takeAt(pick);
        galleryDone[g] = folderDone[f] = true;
        result.moved.append({gallery[g], files[f]});
    }

    // Both sides still have a file at the same path: changed.
    for (int f = 0; f < files.size(); ++f) {
        const int g = pathMate[f];
        if (!folderDone[f] && g >= 0 && !galleryDone[g]) {
            galleryDone[g] = folderDone[f] = true;
            result.changed.append({gallery[g], files[f]});
        }
    }

    for (int g = 0; g < gallery.size(); ++g) {
        if (!galleryDone[g]) {
            result.onlyInGallery << gallery[g];
        }
    }
    for (int f = 0; f < files.size(); ++f) {
        if (!folderDone[f]) {
            result.onlyInFolder << files[f];
        }
    }
    return result;
}

} // namespace

bool Comparison::differs() const
{
    return !moved.isEmpty() || !changed.isEmpty() || !onlyInGallery.isEmpty() || !onlyInFolder.isEmpty();
}

void compare(QPromise<Comparison> &promise, qint64 galleryId, const QString &folder, Mode mode, Control *control)
{
    const QString connection = QStringLiteral("xgallery_sync_compare_%1").arg(quintptr(QThread::currentThreadId()));
    Comparison result;
    {
        QSqlDatabase db = Db::open(connection);
        if (!db.isOpen()) {
            result.error = Db::lastError();
        } else {
            result = doCompare(promise, db, galleryId, folder, mode, control);
        }
    }
    Db::close(connection);
    promise.addResult(result);
}

qint64 bytesToCopy(const Comparison &comparison, Direction direction, bool intoFolder)
{
    // The plans above: a side copies when it follows the other one, or in a merge.
    const bool copies = direction == Direction::Merge
                        || (direction == Direction::FolderLikeGallery) == intoFolder;
    if (!copies) {
        return 0;
    }
    qint64 total = 0;
    for (const File &file : intoFolder ? comparison.onlyInGallery : comparison.onlyInFolder) {
        total += file.size;
    }
    for (const Pair &pair : comparison.changed) {
        total += intoFolder ? pair.gallery.size : pair.folder.size;
    }
    return total;
}

} // namespace FolderSync
