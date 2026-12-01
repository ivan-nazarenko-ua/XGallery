#include "core/freespace.h"
#include "db/database.h"
#include "sync/comscope.h"
#include "sync/fileops.h"
#include "sync/folders.h"
#include "sync/foldersync.h"
#include "sync/gallerywriter.h"
#include "sync/plan.h"
#include "sync/progress.h"
#include "sync/syncdetail.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <QThread>
#include <QTimeZone>

#include <algorithm>
#include <optional>

// Making one side like the other (or merging them).

namespace FolderSync {

using namespace detail;

namespace {

// The progress units a plan needs.
qint64 workOf(const Plan &plan)
{
    qint64 total = qint64(plan.deletes.size() + plan.moves.size()) * StepWeight;
    for (const CopyStep &copy : plan.copies) {
        total += copy.size;
    }
    return total;
}

// Carries the plan out into `result` (counts added to it). The caller begins the progress and, for the
// gallery side, finishes the writer (finishWriter).
void run(const Plan &plan, Progress &progress, Control *control, const Scanner::TrashQuestion &ask,
         GalleryWriter *writer, ApplyResult &result, QString &dbError)
{
    const QDir source(plan.sourceRoot);
    const QDir target(plan.targetRoot);
    Folders folders(plan.targetRoot);
    QSet<QString> touched; // relative folders that lost a file: maybe empty now
    bool allPermanently = false;

    const auto fail = [&result](const QString &relative, const QString &reason) {
        result.failed << shown(relative) + QStringLiteral(" — ") + reason;
    };

    // 1. Files the source doesn't have: their places may be needed below.
    for (int i = 0; i < plan.deletes.size() && dbError.isEmpty(); ++i) {
        if (stopRequested(control)) {
            result.stopped = true;
            break;
        }
        const DeleteStep &step = plan.deletes.at(i);
        progress.show(tr("Видаляю %1 з %2\n%3")
                          .arg(QString::number(i + 1), QString::number(plan.deletes.size()), shown(step.path)));
        QString error;
        const Removal removal = removeFile(target.filePath(step.path), ask, &allPermanently, &error);
        progress.add(StepWeight);
        if (removal == Removal::Gone || removal == Removal::DeletedPermanently) {
            ++(removal == Removal::Gone ? result.deleted : result.deletedPermanently);
            touched.insert(parentOf(step.path));
            if (writer) {
                if (writer->deleted(step.imageId, step.sha256, &dbError)) {
                    result.removedImageIds << step.imageId;
                }
            }
            continue;
        }
        if (!error.isEmpty()) {
            fail(step.path, error);
        }
        if (removal == Removal::Stop) {
            result.stopped = true;
            break;
        }
    }

    // 2. Moves. A target still taken by a file that moves away itself (a swap, a cycle): that file steps aside
    //    under a temporary name first.
    struct Pending
    {
        QString from;
        QString original;
        QString to;
        qint64 imageId;
    };
    QList<Pending> pending;
    for (const MoveStep &move : plan.moves) {
        pending.append({move.from, move.from, move.to, move.imageId});
    }
    const auto targetOf = [&folders](const Pending &p) -> std::optional<QString> {
        const auto dir = folders.make(parentOf(p.to));
        return dir ? std::optional<QString>(joined(*dir, nameOf(p.to))) : std::nullopt;
    };
    int movesDone = 0;
    while (!pending.isEmpty() && !result.stopped && dbError.isEmpty()) {
        bool progressed = false;
        for (qsizetype i = 0; i < pending.size() && dbError.isEmpty();) {
            if (stopRequested(control)) {
                result.stopped = true;
                break;
            }
            const Pending p = pending.at(i);
            const auto to = targetOf(p);
            if (to && QFileInfo::exists(target.filePath(*to))) {
                ++i; // still taken
                continue;
            }
            pending.removeAt(i);
            progressed = true;
            ++movesDone;
            progress.add(StepWeight);
            progress.show(tr("Переміщую %1 з %2\n%3")
                              .arg(QString::number(movesDone), QString::number(plan.moves.size()), shown(p.original)));
            if (!to) {
                fail(p.original, tr("не вдалося створити папку для %1").arg(shown(p.to)));
                continue;
            }
            QFile file(target.filePath(p.from));
            if (!file.rename(target.filePath(*to))) {
                fail(p.original, file.errorString());
                continue;
            }
            ++result.moved;
            touched.insert(parentOf(p.original));
            if (writer) {
                writer->moved(p.imageId, p.original, *to, mtimeOf(target.filePath(*to)), &dbError);
            }
        }
        if (result.stopped || progressed || !dbError.isEmpty()) {
            continue;
        }
        // Every move left is blocked.
        QHash<QString, qsizetype> sourceAt;
        for (qsizetype j = 0; j < pending.size(); ++j) {
            sourceAt.insert(pathKey(pending.at(j).from), j);
        }
        bool unblocked = false;
        for (const Pending &p : std::as_const(pending)) {
            const auto to = targetOf(p);
            const qsizetype j = to ? sourceAt.value(pathKey(*to), -1) : -1;
            if (j < 0) {
                continue;
            }
            Pending &blocker = pending[j];
            const QDir dir(target.filePath(parentOf(blocker.from).isEmpty() ? "." : parentOf(blocker.from)));
            const QString aside = joined(parentOf(blocker.from), freeName(dir, nameOf(blocker.from), AsideSuffix));
            if (QFile::rename(target.filePath(blocker.from), target.filePath(aside))) {
                blocker.from = aside;
                unblocked = true;
                break;
            }
        }
        if (!unblocked) {
            for (const Pending &p : std::as_const(pending)) {
                fail(p.original, tr("на місці вже є інший файл"));
                progress.add(StepWeight);
            }
            pending.clear();
        }
    }
    // Stopped: files that stepped aside get their names back.
    for (const Pending &p : std::as_const(pending)) {
        if (p.from != p.original) {
            QFile::rename(target.filePath(p.from), target.filePath(p.original));
        }
    }

    // 3. Copies, old versions replaced only once the new one is complete.
    for (int i = 0; i < plan.copies.size() && !result.stopped && dbError.isEmpty(); ++i) {
        if (stopRequested(control)) {
            result.stopped = true;
            break;
        }
        const CopyStep &step = plan.copies.at(i);
        const QString text = tr("Копіюю %1 з %2\n%3")
                                 .arg(QString::number(i + 1), QString::number(plan.copies.size()), shown(step.target));
        progress.show(text);
        const auto dir = folders.make(parentOf(step.target));
        if (!dir) {
            fail(step.target, tr("не вдалося створити папку"));
            progress.add(step.size);
            continue;
        }
        const QDir partDir(target.filePath(dir->isEmpty() ? "." : *dir));
        QString relative = joined(*dir, nameOf(step.target));
        if (step.numberOnClash) {
            relative = joined(*dir, numberedName(partDir, nameOf(step.target)));
        }
        const QString destination = target.filePath(relative);
        if (!step.replace && QFileInfo::exists(destination)) {
            fail(step.target, tr("на місці вже є інший файл"));
            progress.add(step.size);
            continue;
        }
        // The database's own room (owner's rule): files coming into the gallery get records, so its drive must
        // keep the reserve whatever the gallery's drive; a folder copy only must not eat into it.
        if (!FreeSpace::keepsDbReserve(partDir.path(), step.size, writer != nullptr)) {
            result.reserveReached = true;
            break;
        }
        const QString part = partDir.filePath(freeName(partDir, nameOf(relative), PartSuffix));
        QString sha256;
        QString error;
        const CopyOutcome outcome = copyToPart(source.filePath(step.source), part, progress, control, text,
                                               writer ? &sha256 : nullptr, &error);
        if (outcome == CopyOutcome::Stopped) {
            result.stopped = true;
            break;
        }
        if (outcome == CopyOutcome::Failed) {
            // The part is gone already. No room for it: neither for the copies after it.
            if (FreeSpace::isOutOfSpace(partDir.path(), step.size)) {
                fail(step.target, tr("на диску закінчилося місце (%1)").arg(FreeSpace::driveOf(partDir.path())));
                result.outOfSpace = true;
                break;
            }
            fail(step.target, error);
            continue;
        }
        if (step.replace) {
            const Removal removal = removeFile(destination, ask, &allPermanently, &error);
            if (removal == Removal::Left || removal == Removal::Stop) {
                QFile::remove(part);
                if (!error.isEmpty()) {
                    fail(step.target, error);
                }
                if (removal == Removal::Stop) {
                    result.stopped = true;
                    break;
                }
                continue;
            }
            if (removal == Removal::DeletedPermanently) {
                ++result.deletedPermanently;
            }
        }
        QFile file(part);
        if (!file.rename(destination)) {
            fail(step.target, file.errorString());
            QFile::remove(part);
            continue;
        }
        ++(step.replace ? result.replaced : writer ? result.added : result.copied);
        if (nameOf(relative) != nameOf(step.target)) {
            ++result.renamed;
        }
        if (writer) {
            const QFileInfo info(destination);
            const qint64 mtime = info.lastModified(QTimeZone::UTC).toMSecsSinceEpoch();
            if (step.replace) {
                writer->replaced(step.imageId, info.size(), mtime, sha256, step.oldSha256, &dbError);
            } else {
                writer->added(relative, info.size(), mtime, sha256);
            }
        }
    }

    // 4. Folders the job emptied, deepest first. Only a courtesy: whatever Windows refuses stays.
    QStringList emptied(touched.cbegin(), touched.cend());
    std::sort(emptied.begin(), emptied.end(), [](const QString &a, const QString &b) {
        return a.count('/') > b.count('/');
    });
    QSet<QString> removed;
    for (QString dir : std::as_const(emptied)) {
        while (!dir.isEmpty() && !removed.contains(pathKey(dir))) {
            const QString absolute = target.filePath(dir);
            if (!Scanner::isRealFolder(QFileInfo(absolute)) || !QDir().rmdir(absolute)) {
                break;
            }
            removed.insert(pathKey(dir));
            ++result.removedFolders;
            dir = parentOf(dir);
        }
    }
}

// Commits what the gallery side did (also when stopped), or rolls back after a DB error.
void finishWriter(GalleryWriter &writer, QString &dbError, ApplyResult &result)
{
    if (dbError.isEmpty()) {
        writer.finish(&dbError);
    } else {
        writer.abort();
    }
    result.error = dbError;
}

} // namespace

void applyToFolder(QPromise<ApplyResult> &promise, const QString &rootFolder, const QString &folder,
                   const Comparison &comparison, Control *control, const Scanner::TrashQuestion &ask)
{
    const ComScope com;
    Plan plan{rootFolder, folder, {}, {}, {}};
    for (const File &file : comparison.onlyInFolder) {
        plan.deletes.append({file.path});
    }
    for (const Pair &pair : comparison.moved) {
        plan.moves.append({pair.folder.path, pair.gallery.path});
    }
    for (const File &file : comparison.onlyInGallery) {
        plan.copies.append({file.path, file.path, file.size});
    }
    for (const Pair &pair : comparison.changed) {
        plan.copies.append({pair.gallery.path, pair.folder.path, pair.gallery.size, true});
    }
    ApplyResult result;
    QString dbError;
    Progress progress(promise);
    progress.begin(workOf(plan));
    run(plan, progress, control, ask, nullptr, result, dbError);
    promise.addResult(result);
}

void applyToGallery(QPromise<ApplyResult> &promise, qint64 galleryId, const QString &rootFolder,
                    const QString &folder, const Comparison &comparison, Control *control,
                    const Scanner::TrashQuestion &ask)
{
    const ComScope com;
    const QString connection = QStringLiteral("xgallery_sync_apply_%1").arg(quintptr(QThread::currentThreadId()));
    ApplyResult result;
    {
        QSqlDatabase db = Db::open(connection);
        GalleryWriter writer(db, galleryId);
        if (!db.isOpen()) {
            result.error = Db::lastError();
        } else if (writer.begin(&result.error)) {
            Plan plan{folder, rootFolder, {}, {}, {}};
            for (const File &file : comparison.onlyInGallery) {
                plan.deletes.append({file.path, file.imageId, file.sha256});
            }
            for (const Pair &pair : comparison.moved) {
                plan.moves.append({pair.gallery.path, pair.folder.path, pair.gallery.imageId});
            }
            for (const File &file : comparison.onlyInFolder) {
                plan.copies.append({file.path, file.path, file.size});
            }
            for (const Pair &pair : comparison.changed) {
                plan.copies.append({pair.folder.path, pair.gallery.path, pair.folder.size, true,
                                    pair.gallery.imageId, pair.gallery.sha256});
            }
            QString dbError;
            Progress progress(promise);
            progress.begin(workOf(plan));
            run(plan, progress, control, ask, &writer, result, dbError);
            finishWriter(writer, dbError, result);
        }
    }
    Db::close(connection);
    promise.addResult(result);
}

void merge(QPromise<ApplyResult> &promise, qint64 galleryId, const QString &rootFolder, const QString &folder,
           const Comparison &comparison, Control *control)
{
    // Nothing is deleted: no question can come up.
    const Scanner::TrashQuestion never = [](const QString &, Scanner::TrashProblem, const QString &) {
        return Scanner::TrashChoice::Stop;
    };
    const QString connection = QStringLiteral("xgallery_sync_merge_%1").arg(quintptr(QThread::currentThreadId()));
    ApplyResult result;
    {
        QSqlDatabase db = Db::open(connection);
        GalleryWriter writer(db, galleryId);
        if (!db.isOpen()) {
            result.error = Db::lastError();
        } else if (writer.begin(&result.error)) {
            // Each side gets the other's content it lacks, at the same path; a taken name gets " (1)".
            Plan toFolder{rootFolder, folder, {}, {}, {}};
            Plan toGallery{folder, rootFolder, {}, {}, {}};
            for (const File &file : comparison.onlyInGallery) {
                toFolder.copies.append({file.path, file.path, file.size, false, 0, {}, true});
            }
            for (const File &file : comparison.onlyInFolder) {
                toGallery.copies.append({file.path, file.path, file.size, false, 0, {}, true});
            }
            for (const Pair &pair : comparison.changed) {
                toFolder.copies.append({pair.gallery.path, pair.folder.path, pair.gallery.size, false, 0, {}, true});
                toGallery.copies.append({pair.folder.path, pair.gallery.path, pair.folder.size, false, 0, {}, true});
            }
            QString dbError;
            Progress progress(promise);
            progress.begin(workOf(toFolder) + workOf(toGallery));
            run(toFolder, progress, control, never, nullptr, result, dbError);
            if (!result.stopped) {
                run(toGallery, progress, control, never, &writer, result, dbError);
            }
            finishWriter(writer, dbError, result);
        }
    }
    Db::close(connection);
    promise.addResult(result);
}

} // namespace FolderSync
