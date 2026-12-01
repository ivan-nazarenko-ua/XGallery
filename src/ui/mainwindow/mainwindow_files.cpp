#include "core/freespace.h"
#include "core/mediafiles.h"
#include "download/downloaddialog.h"
#include "scan/scanner.h"
#include "ui/busydialog.h"
#include "ui/duplicatesdialog.h"
#include "ui/gallerydialog.h"
#include "ui/imagemetadialog.h"
#include "ui/imageviewer.h"
#include "ui/mainwindow/mainwindow.h"
#include "ui/mainwindow/roomcheck.h"
#include "ui/trashprompt.h"
#include "ui/widgets/wrappedtext.h"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QMessageBox>
#include <QPushButton>
#include <QStatusBar>
#include <QTimeZone>
#include <QUrl>
#include <QtConcurrent>

// Single files: viewer, Recycle Bin, rename, export, rewritten files.

void MainWindow::openThumbnail(int index)
{
    if (!inCollection()) {
        openCollection(index);
        return;
    }
    const Gallery *gallery = currentGallery();
    if (!gallery || index < 0 || index >= m_pageRecords.size()) {
        return;
    }
    const QString path = absolutePath(m_pageRecords[index].relativePath);
    const MediaFiles::Kind kind = MediaFiles::kindOf(path);
    if (kind == MediaFiles::Kind::Other) {
        return; // nothing to open for now
    }
    if (!QFileInfo::exists(path)) {
        QMessageBox::warning(this, tr("Файл не знайдено"),
                             tr("Файлу більше немає:\n%1\n\nЗроби рескан.").arg(QDir::toNativeSeparators(path)));
        return;
    }

    if (kind == MediaFiles::Kind::Video) {
        if (!QDesktopServices::openUrl(QUrl::fromLocalFile(path))) {
            QMessageBox::warning(this, tr("Відео"),
                                 tr("Не вдалося відкрити файл:\n%1\n\nМожливо, у Windows немає програми для цього типу файлів.")
                                     .arg(QDir::toNativeSeparators(path)));
        }
        return;
    }

    // The arrows in the viewer walk through the images of the whole collection (not just this
    // page), by file name like the grid; videos and other files are skipped.
    const QList<ImageRecord> all = Db::searchImages(gallery->id, collectionQuery(), 0, -1, nullptr,
                                                    Db::SortOrder::Classic);
    QStringList paths;
    QHash<QString, qint64> idOf; // path -> record, for deleting from the viewer
    paths.reserve(all.size());
    int current = 0;
    for (const ImageRecord &rec : all) {
        if (MediaFiles::kindOf(rec.relativePath) != MediaFiles::Kind::Image) {
            continue;
        }
        if (rec.id == m_pageRecords[index].id) {
            current = int(paths.size());
        }
        paths << absolutePath(rec.relativePath);
        idOf.insert(paths.last(), rec.id);
    }
    if (paths.isEmpty()) {
        paths << path;
        idOf.insert(path, m_pageRecords[index].id);
    }

    auto *viewer = new ImageViewer(paths, current, gallery->allowUpscale, this);
    // A rotated file was saved: refresh its record (size/hash) and the thumbnail.
    const qint64 galleryId = gallery->id;
    const QString root = gallery->rootFolder;
    connect(viewer, &ImageViewer::fileChanged, this, [this, galleryId, root](const QString &file) {
        fileRewritten(galleryId, root, file);
    });
    viewer->setDeleteHandler([this, viewer, galleryId, idOf](const QString &file) {
        return trashImageFile(viewer, galleryId, idOf.value(file), file);
    });
    viewer->show();
}

bool MainWindow::trashImageFile(QWidget *messageParent, qint64 galleryId, qint64 imageId, const QString &path)
{
    if (isBusy()) {
        // A background job (rescan, import…) works with the same records right now.
        QMessageBox::warning(messageParent, tr("Видалити файл"),
                             tr("Зачекайте, доки завершиться поточна операція, і спробуйте ще раз."));
        return false;
    }
    // A file already gone from disk only needs to leave the DB. Never deleted permanently without a "yes".
    bool permanently = false;
    if (QFileInfo::exists(path)) {
        QString error;
        const Scanner::RecycleOutcome outcome = Scanner::recycleFile(path, &error);
        if (outcome == Scanner::RecycleOutcome::NotRecyclable) {
            if (TrashPrompt::ask(messageParent, tr("Видалити файл"), path, Scanner::TrashProblem::NotRecyclable,
                                 QString(), false)
                != Scanner::TrashChoice::DeletePermanently) {
                return false;
            }
            QFile file(path);
            if (!file.remove()) {
                QMessageBox::warning(messageParent, tr("Видалити файл"),
                                     tr("Не вдалося видалити файл:\n%1\n\n%2")
                                         .arg(QDir::toNativeSeparators(path), file.errorString()));
                return false;
            }
            permanently = true;
        } else if (outcome == Scanner::RecycleOutcome::Failed) {
            TrashPrompt::ask(messageParent, tr("Видалити файл"), path, Scanner::TrashProblem::Failed, error, false);
            return false;
        }
    }
    if (imageId != 0) {
        if (!Db::deleteImages(galleryId, {imageId})) {
            QMessageBox::warning(messageParent, tr("Помилка БД"),
                                 tr("Файл у Кошику, але прибрати запис з бази не вдалося:\n%1\n\nЗроби рескан.")
                                     .arg(Db::lastError()));
        }
        m_selectedIds.remove(imageId);
    }
    statusBar()->showMessage((permanently ? tr("Видалено остаточно: %1") : tr("У Кошику: %1"))
                                 .arg(QFileInfo(path).fileName()),
                             5000);
    // A viewer may outlive a gallery switch: the window shows another gallery then, nothing to refresh.
    const Gallery *current = currentGallery();
    if (current && current->id == galleryId) {
        reloadTags();
        loadPage(m_offset);
    }
    return true;
}

void MainWindow::fileRewritten(qint64 galleryId, const QString &root, const QString &file)
{
    const QFileInfo fi(file);
    // Can't be read right now: the record stays as it is (an empty hash would stick, since rescan
    // trusts size + date, and would pair the file with others as "duplicates"). Rescan sees the new
    // size/date and hashes the file then.
    const QString sha256 = Scanner::fileSha256(file);
    if (!sha256.isEmpty()) {
        Db::updateImageFile(galleryId, QDir(root).relativeFilePath(file), fi.size(),
                            fi.lastModified(QTimeZone::UTC).toMSecsSinceEpoch(), sha256);
    }
    const Gallery *current = currentGallery();
    if (current && current->id == galleryId && !isBusy()) {
        loadPage(m_offset);
    }
}

// Copies the dialog's file to where the user chose. Inside the gallery, the copy is a new
// gallery file (after a question); a place the gallery ignores is just a place on disk.
void MainWindow::exportFile(ImageMetaDialog &dialog, qint64 galleryId, const QString &root,
                            const QString &destination)
{
    const QString title = tr("Експорт файлу");
    const QString source = dialog.filePath();
    const QFileInfo target(destination);
    const std::optional<QString> galleryFolder =
        Scanner::isIgnoredFile(destination) ? std::nullopt : Scanner::folderInGallery(root, target.absolutePath());

    if (!galleryFolder) {
        dialog.setExporting(true);
        auto *watcher = new QFutureWatcher<bool>(this);
        runBusy(watcher, tr("Експортую файл…"));
        connect(watcher, &QFutureWatcherBase::finished, &dialog, [this, watcher, &dialog, title, destination] {
            dialog.setExporting(false);
            const QString shown = QDir::toNativeSeparators(destination);
            if (watcher->result()) {
                QMessageBox::information(&dialog, title, tr("Файл збережено:\n%1").arg(shown));
            } else {
                QMessageBox::warning(&dialog, title, tr("Не вдалося скопіювати файл:\n%1").arg(shown));
            }
        });
        watcher->setFuture(QtConcurrent::run([source, destination] {
            return Scanner::exportCopy(source, destination);
        }));
        return;
    }

    QString question = tr("Це місце всередині поточної галереї. Справді створити дублікат файлу?\n\n%1")
                           .arg(QDir::toNativeSeparators(destination));
    if (target.exists()) {
        question += "\n\n" + tr("Файл із такою назвою вже є. Його не буде замінено: копія отримає номер у назві.");
    }
    QMessageBox box(QMessageBox::Question, title, question, QMessageBox::NoButton, &dialog);
    QPushButton *yes = box.addButton(tr("Створити дублікат"), QMessageBox::AcceptRole);
    QPushButton *no = box.addButton(tr("Скасувати"), QMessageBox::RejectRole);
    box.setDefaultButton(no);
    box.exec();
    if (box.clickedButton() != yes) {
        return;
    }

    if (FreeSpace::dbReserveReached()) {
        QMessageBox::warning(&dialog, title, FreeSpace::reserveRefusal());
        return;
    }
    const Scanner::ImportItem item{source, *galleryFolder, target.fileName(), true};
    dialog.setExporting(true);
    auto *watcher = new QFutureWatcher<Scanner::ImportStats>(this);
    runBusy(watcher, tr("Експортую файл…"));
    connect(watcher, &QFutureWatcherBase::finished, &dialog, [this, watcher, &dialog, title] {
        dialog.setExporting(false);
        const Scanner::ImportStats stats = watcher->result();
        reloadTags();
        if (!isBusy()) {
            loadPage(m_offset);
        }
        if (stats.copied > 0 && stats.error.isEmpty()) {
            QMessageBox::information(&dialog, title, tr("Дублікат створено й додано в галерею."));
        } else if (stats.reserveReached) {
            QMessageBox::warning(&dialog, title, FreeSpace::reserveRefusal());
        } else {
            QMessageBox::warning(&dialog, title, stats.error.isEmpty()
                                                     ? tr("Не вдалося скопіювати файл:\n%1").arg(stats.failed.join('\n'))
                                                     : stats.error);
        }
    });
    watcher->setFuture(QtConcurrent::run([galleryId, root, item](QPromise<Scanner::ImportStats> &promise) {
        Scanner::importFiles(promise, galleryId, root, {item});
    }));
}

// Renames the file on disk and in its record. On any failure the old name stays and the user is told why.
bool MainWindow::renameImageFile(qint64 galleryId, const ImageRecord &record, const QString &newName)
{
    const QString path = absolutePath(record.relativePath);
    const QFileInfo current(path);
    const QString newPath = current.dir().filePath(newName);

    QString problem;
    QFile file(path);
    if (!Scanner::isValidFileName(newName)) {
        problem = tr("Назва порожня або недопустима. Не можна використовувати символи \\ / : * ? \" < > |, "
                     "назви пристроїв Windows (CON, NUL тощо), а також крапку чи пробіл у кінці.");
    } else if (Scanner::isIgnoredFile(newPath)) {
        problem = tr("Файли з такою назвою галерея не зберігає (.db, .ini та службові файли).");
    } else if (QFileInfo::exists(newPath) && newName.compare(current.fileName(), Qt::CaseInsensitive) != 0) {
        problem = tr("Файл із такою назвою вже існує."); // a change of letter case only is fine
    } else if (!file.rename(newPath)) {
        problem = file.errorString();
    } else {
        const qsizetype slash = record.relativePath.lastIndexOf('/');
        if (Db::renameImage(galleryId, record.id, record.relativePath.left(slash + 1) + newName, newName)) {
            return true;
        }
        problem = Db::lastError();
        QFile::rename(newPath, path); // the record can't follow, so the file goes back
    }
    QMessageBox::warning(this, tr("Перейменувати файл"),
                         tr("Не вдалося перейменувати файл, лишилася стара назва:\n%1\n\n%2")
                             .arg(current.fileName(), problem));
    return false;
}
