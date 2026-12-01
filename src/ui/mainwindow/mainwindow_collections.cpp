#include "core/mediafiles.h"
#include "core/thumbcache.h"
#include "download/downloaddialog.h"
#include "scan/scanner.h"
#include "ui/busydialog.h"
#include "ui/collectiondialog.h"
#include "ui/duplicatesdialog.h"
#include "ui/gallerydialog.h"
#include "ui/imagemetadialog.h"
#include "ui/mainwindow/mainwindow.h"
#include "ui/mainwindow/roomcheck.h"
#include "ui/trashprompt.h"
#include "ui/widgets/wrappedtext.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFutureWatcher>
#include <QGroupBox>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QStatusBar>
#include <QToolButton>
#include <QtConcurrent>

// Collections: open, close, properties, delete, rename all.

QString MainWindow::collectionDisplayName(const CollectionRecord &collection)
{
    if (!collection.name.isEmpty()) {
        return collection.name;
    }
    return collection.virtualPath.isEmpty() ? noTagsDisplayName() : collection.virtualPath;
}

void MainWindow::updateCollectionModeUi()
{
    const bool open = inCollection();
    for (QWidget *widget : std::initializer_list<QWidget *>{m_includeEdit, m_exactCheck, m_searchButton,
                                                            m_clearSearchButton, m_sortCombo, m_tagsBox}) {
        widget->setEnabled(!open);
    }
    m_excludeEdit->setEnabled(!open && !m_exactCheck->isChecked());
    m_collectionBar->setVisible(open);
}

void MainWindow::openCollection(int index)
{
    if (isBusy() || index < 0 || index >= m_pageCollections.size()) {
        return;
    }
    m_collectionsOffset = m_offset;
    m_openCollectionId = m_pageCollections[index].id;
    updateCollectionModeUi();
    loadPage(0);
}

void MainWindow::closeCollection()
{
    if (isBusy() || !inCollection()) {
        return;
    }
    m_openCollectionId = 0;
    updateCollectionModeUi();
    loadPage(m_collectionsOffset);
}

void MainWindow::editCollection(int index)
{
    const Gallery *gallery = currentGallery();
    if (isBusy() || !gallery || index < 0 || index >= m_pageCollections.size()) {
        return;
    }
    showCollectionDialog(gallery->id, m_pageCollections[index].id, m_thumbButtons[index]->icon().pixmap(ThumbnailSize));
}

void MainWindow::showCollectionDialog(qint64 galleryId, qint64 collectionId, QPixmap cover)
{
    // After "Редагувати теги…" (Edit tags…) the window opens again with fresh data (owner's rule): the collection the files are in
    // now, which may be another one (the files joined an existing collection) with its own name and rating.
    while (!isBusy()) {
        const CollectionRecord collection = Db::collection(galleryId, collectionId);
        if (collection.id == 0) {
            loadPage(m_offset); // gone meanwhile
            return;
        }
        if (cover.isNull() && !collection.coverPath.isEmpty()) {
            cover = QPixmap::fromImage(
                ThumbCache::thumbnail(absolutePath(collection.coverPath), collection.coverSha256, ThumbnailSize));
        }

        // "Редагувати теги…" (Edit tags…): all its files in the bulk edit (other files too, so the collection moves whole), the
        // selection untouched (owner's rule); one image/video gets its own metadata dialog, one other file nothing.
        Db::TagQuery filesQuery;
        filesQuery.collectionId = collection.id;
        const QList<ImageRecord> files = Db::searchImages(galleryId, filesQuery, 0, -1, nullptr,
                                                          Db::SortOrder::Classic);
        const bool canEditTags = files.size() > 1
                                 || (files.size() == 1
                                     && MediaFiles::kindOf(files.first().relativePath) != MediaFiles::Kind::Other);

        CollectionDialog dialog(collection, cover, Db::defaultCollectionName(galleryId, collection.virtualPath),
                                canEditTags, this);
        const int result = dialog.exec();
        if (result == CollectionDialog::DeleteRequested) {
            deleteCollectionFiles(galleryId, collection);
            return;
        }
        if (result != QDialog::Accepted && result != CollectionDialog::EditTagsRequested) {
            return;
        }
        if (!Db::updateCollection(galleryId, collection.id, dialog.name(), dialog.nameManual(), dialog.rating())) {
            QMessageBox::warning(this, tr("Помилка БД"), tr("Не вдалося зберегти колекцію:\n%1").arg(Db::lastError()));
            return;
        }
        CollectionRecord saved = collection;
        saved.name = dialog.name();
        statusBar()->showMessage(tr("Збережено колекцію: %1").arg(collectionDisplayName(saved)), 5000);
        loadPage(m_offset);
        if (result != CollectionDialog::EditTagsRequested) {
            return;
        }

        // Name and rating are saved first (above); the tag edit may then move the files to another collection.
        if (files.size() > 1) {
            editTagsOfImages(galleryId, files);
        } else {
            editSingleImage(galleryId, files.first());
        }
        // Where the files are now (the first one still there: a single file may have been deleted).
        collectionId = 0;
        for (const ImageRecord &file : files) {
            collectionId = Db::collectionOfImage(galleryId, file.id);
            if (collectionId != 0) {
                break;
            }
        }
        if (collectionId == 0) {
            return;
        }
        cover = QPixmap(); // the cover may have changed too
    }
}

void MainWindow::deleteCollectionFiles(qint64 galleryId, const CollectionRecord &collection)
{
    if (isBusy()) {
        return;
    }
    Db::TagQuery query;
    query.collectionId = collection.id;
    const QList<ImageRecord> records = Db::searchImages(galleryId, query, 0, -1, nullptr, Db::SortOrder::Classic);
    const QString root = currentGallery() ? currentGallery()->rootFolder : QString();
    QStringList paths;
    QHash<QString, qint64> idOf;
    for (const ImageRecord &record : records) {
        const QString path = QDir(root).filePath(record.relativePath);
        paths << path;
        idOf.insert(path, record.id);
    }
    if (paths.isEmpty()) {
        loadPage(m_offset);
        return;
    }

    auto *watcher = new QFutureWatcher<Scanner::TrashResult>(this);
    runBusy(watcher, tr("Переміщую файли колекції в Кошик…"));
    auto stop = std::make_shared<std::atomic_bool>(false);
    m_busyDialog->setStopHandler([stop] { *stop = true; });
    const QString name = collectionDisplayName(collection);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, galleryId, idOf, name] {
        const Scanner::TrashResult result = watcher->future().resultCount() > 0 ? watcher->result()
                                                                                : Scanner::TrashResult{};
        QList<qint64> ids;
        for (const QString &path : result.trashed + result.deleted) {
            ids << idOf.value(path);
        }
        bool dbOk = true;
        if (!ids.isEmpty()) {
            dbOk = Db::deleteImages(galleryId, ids);
            for (qint64 id : std::as_const(ids)) {
                m_selectedIds.remove(id);
            }
        }
        reloadTags();
        loadPage(m_offset);

        QString message;
        if (result.stopped) {
            message = tr("Видалення перервано. У Кошику: %1 з %2 файлів, решта залишилась у колекції.")
                          .arg(result.trashed.size()).arg(idOf.size());
        }
        if (!result.deleted.isEmpty()) {
            message += (message.isEmpty() ? QString() : "\n\n")
                       + tr("Видалено остаточно, без Кошика (з вашої згоди): %1.").arg(result.deleted.size());
        }
        if (!result.failed.isEmpty()) {
            QStringList shown = result.failed.mid(0, 20);
            for (QString &path : shown) {
                path = QDir::toNativeSeparators(path);
            }
            if (result.failed.size() > shown.size()) {
                shown << tr("… і ще %1").arg(result.failed.size() - shown.size());
            }
            message += (message.isEmpty() ? QString() : "\n\n")
                       + tr("Ці файли не вдалося перемістити в Кошик, вони залишились на місці й у базі:\n\n%1")
                             .arg(shown.join('\n'));
        }
        if (!dbOk) {
            message += (message.isEmpty() ? QString() : "\n\n")
                       + tr("Файли в Кошику, але прибрати записи з бази не вдалося:\n%1\n\nЗроби рескан.")
                             .arg(Db::lastError());
        }
        if (!message.isEmpty()) {
            QMessageBox::warning(this, tr("Видалити колекцію"), message);
        } else {
            statusBar()->showMessage(tr("Колекцію «%1» видалено, у Кошику файлів: %2").arg(name).arg(ids.size()), 8000);
        }
    });
    // Asked from the worker; it waits for the answer. Nothing is deleted permanently without a "yes".
    const Scanner::TrashQuestion ask = [this](const QString &path, Scanner::TrashProblem problem,
                                              const QString &error) {
        Scanner::TrashChoice choice = Scanner::TrashChoice::Stop;
        QMetaObject::invokeMethod(this, [&] { choice = askAboutTrashProblem(path, problem, error); },
                                  Qt::BlockingQueuedConnection);
        return choice;
    };
    watcher->setFuture(QtConcurrent::run([paths, stop, ask](QPromise<Scanner::TrashResult> &promise) {
        Scanner::moveFilesToTrash(promise, paths, stop.get(), ask);
    }));
}

Scanner::TrashChoice MainWindow::askAboutTrashProblem(const QString &path, Scanner::TrashProblem problem,
                                                      const QString &error)
{
    // Over the progress window when it is shown (it is modal).
    QWidget *parent = m_busyDialog->isVisible() ? static_cast<QWidget *>(m_busyDialog) : this;
    return TrashPrompt::ask(parent, tr("Видалити колекцію"), path, problem, error, true);
}

void MainWindow::renameAllCollections()
{
    const Gallery *gallery = currentGallery();
    if (isBusy()) {
        return;
    }
    const QString title = tr("Перейменувати всі колекції");
    if (!gallery) {
        QMessageBox::information(this, title, tr("Спершу створи галерею."));
        return;
    }

    QMessageBox box(QMessageBox::Question, title,
                    tr("Дати колекціям галереї «%1» імена за замовчуванням (тег з останньої групи та найменше число)?\n\n"
                       "Імена, задані вручну, можна зберегти або теж замінити. Повернути старі імена не вийде.")
                        .arg(gallery->name),
                    QMessageBox::NoButton, this);
    QPushButton *automatic = box.addButton(tr("Перейменувати лише автоматичні імена"), QMessageBox::AcceptRole);
    QPushButton *all = box.addButton(tr("Перейменувати загалом всі колекції"), QMessageBox::DestructiveRole);
    QPushButton *cancel = box.addButton(tr("Скасувати"), QMessageBox::RejectRole);
    box.setDefaultButton(cancel);
    box.exec();
    if (box.clickedButton() != automatic && box.clickedButton() != all) {
        return;
    }

    const int renamed = Db::renameCollections(gallery->id, box.clickedButton() == automatic);
    if (renamed < 0) {
        QMessageBox::warning(this, tr("Помилка БД"), tr("Не вдалося перейменувати колекції:\n%1").arg(Db::lastError()));
        return;
    }
    statusBar()->showMessage(tr("Перейменовано колекцій: %1").arg(renamed), 5000);
    loadPage(m_offset); // the names sort the collections
}
