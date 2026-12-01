#include "core/freespace.h"
#include "download/downloaddialog.h"
#include "scan/scanner.h"
#include "ui/busydialog.h"
#include "ui/mainwindow/mainwindow.h"
#include "ui/mainwindow/roomcheck.h"
#include "ui/mainwindow/settingskeys.h"
#include "ui/widgets/wrappedtext.h"

#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QInputDialog>
#include <QMessageBox>
#include <QtConcurrent>

// Adding files: import of files and folders, downloads.

QString MainWindow::chooseRootTag(const QString &title, const QString &suggestion)
{
    const Gallery *gallery = currentGallery();
    if (!gallery) {
        return {};
    }
    // Real folders only, whatever the setting: a link leads outside the gallery, and the import
    // refuses a target folder outside it.
    QStringList folders = Scanner::realSubfolders(gallery->rootFolder);
    int current = 0;
    if (!suggestion.isEmpty()) {
        current = int(folders.indexOf(suggestion));
        if (current < 0) {
            folders.prepend(suggestion);
            current = 0;
        }
    }
    // The folder chosen last time for this gallery wins, while it still exists (the suggestion stays in the list).
    const QString remembered = Db::gallerySetting(gallery->id, SettingsKeys::ImportRootFolder);
    if (!remembered.isEmpty()) {
        for (int i = 0; i < folders.size(); ++i) {
            if (folders[i].compare(remembered, Qt::CaseInsensitive) == 0
                && QFileInfo(QDir(gallery->rootFolder).filePath(folders[i])).isDir()) {
                current = i;
                break;
            }
        }
    }

    for (;;) {
        bool ok = false;
        const QString name = QInputDialog::getItem(this, title,
                                                   tr("Папка галереї (вона ж перший тег).\n"
                                                      "Можна вписати нову назву — папку буде створено:"),
                                                   folders, current, true, &ok)
                                 .trimmed();
        if (!ok) {
            return {};
        }
        // Windows-forbidden characters only; a comma is fine (the tag gets a space instead).
        if (!Scanner::isValidFolderName(name)) {
            QMessageBox::warning(this, title,
                                 tr("Недопустима назва папки. Не можна використовувати символи \\ / : * ? \" < > |"));
            continue;
        }
        Db::setGallerySetting(gallery->id, SettingsKeys::ImportRootFolder, name);
        return name;
    }
}

void MainWindow::addFilesToGallery()
{
    const Gallery *gallery = currentGallery();
    if (isBusy()) {
        return;
    }
    if (!gallery) {
        QMessageBox::information(this, tr("Додати файли"), tr("Спершу створи галерею."));
        return;
    }
    if (FreeSpace::dbReserveReached()) {
        QMessageBox::warning(this, tr("Додати файли"), FreeSpace::reserveRefusal());
        return;
    }
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("Обери файли для додавання в галерею"));
    if (files.isEmpty()) {
        return;
    }
    const QString tag = chooseRootTag(tr("Додати файли"), QString());
    if (tag.isEmpty()) {
        return;
    }

    runImport([files, tag] {
        QList<Scanner::ImportItem> items;
        for (const QString &file : files) {
            items.append({file, tag});
        }
        return items;
    });
}

void MainWindow::addFolderToGallery()
{
    const Gallery *gallery = currentGallery();
    if (isBusy()) {
        return;
    }
    if (!gallery) {
        QMessageBox::information(this, tr("Додати папку"), tr("Спершу створи галерею."));
        return;
    }
    if (FreeSpace::dbReserveReached()) {
        QMessageBox::warning(this, tr("Додати папку"), FreeSpace::reserveRefusal());
        return;
    }
    const QString source = QFileDialog::getExistingDirectory(this, tr("Обери папку для додавання в галерею"));
    if (source.isEmpty()) {
        return;
    }

    const QDir sourceDir(source);
    const QDir::Filters fileFilter = QDir::Files | QDir::Readable | QDir::Hidden | QDir::System;
    bool hasOwnFiles = false;
    for (const QString &name : sourceDir.entryList(fileFilter)) {
        if (!Scanner::isIgnoredFile(sourceDir.filePath(name))) {
            hasOwnFiles = true;
            break;
        }
    }

    // Every file under `from`, going to `tag` + its subfolder path below `from`.
    // Folder links as in rescan: only with the setting, never in circles.
    const bool followLinks = m_followLinksAction->isChecked();
    auto collectInto = [followLinks](const QString &from, const QString &tag, QList<Scanner::ImportItem> &items) {
        const QDir base(from);
        Scanner::forEachFile(from, followLinks, [&](const QString &file) {
            if (!Scanner::isIgnoredFile(file)) {
                const QString sub = base.relativeFilePath(QFileInfo(file).absolutePath());
                items.append({file, QDir::cleanPath(tag + '/' + sub)});
            }
            return true;
        });
    };

    if (hasOwnFiles) {
        // Files right in the chosen folder: everything goes under one root tag.
        const QString tag = chooseRootTag(tr("Додати папку"), sourceDir.dirName());
        if (tag.isEmpty()) {
            return;
        }
        runImport([source, tag, collectInto] {
            QList<Scanner::ImportItem> items;
            collectInto(source, tag, items);
            return items;
        });
        return;
    }

    // Only subfolders: each first-level subfolder is a root tag of its own.
    QStringList subfolders;
    const QFileInfoList entries = sourceDir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden);
    for (const QFileInfo &entry : entries) {
        if (followLinks || Scanner::isRealFolder(entry)) {
            subfolders << entry.fileName();
        }
    }
    if (subfolders.isEmpty()) {
        QMessageBox::information(this, tr("Додати папку"), tr("У цій папці немає файлів для додавання."));
        return;
    }
    runImport([sourceDir, subfolders, collectInto] {
        QList<Scanner::ImportItem> items;
        for (const QString &sub : subfolders) {
            collectInto(sourceDir.filePath(sub), sub, items);
        }
        return items;
    });
}

void MainWindow::runImport(std::function<QList<Scanner::ImportItem>()> collect)
{
    const Gallery *gallery = currentGallery();
    if (!gallery) {
        return;
    }
    const qint64 galleryId = gallery->id;
    const QString root = gallery->rootFolder;

    // Step 1: walk the source folders off the UI thread (and add up their sizes, for the room on the drive).
    using Collected = QPair<QList<Scanner::ImportItem>, qint64>;
    auto *collector = new QFutureWatcher<Collected>(this);
    runBusy(collector, tr("Шукаю файли для додавання…"));
    connect(collector, &QFutureWatcherBase::finished, this, [this, collector, galleryId, root] {
        const Collected collected = collector->result();
        const QList<Scanner::ImportItem> &items = collected.first;
        const qint64 bytes = collected.second;
        if (items.isEmpty()) {
            QMessageBox::information(this, tr("Додавання в галерею"), tr("Немає файлів для додавання."));
            return;
        }
        if (FreeSpace::dbReserveReached()) {
            QMessageBox::warning(this, tr("Додавання в галерею"), FreeSpace::reserveRefusal());
            return;
        }
        if (!confirmRoom(this, tr("Додавання в галерею"), {{root, bytes}},
                         tr("Дублікати не копіюються, тож насправді може знадобитися менше."))) {
            return;
        }

        // Step 2: copy + register. "Перервати" (Stop) stops after the current file; what is copied stays.
        auto *importer = new QFutureWatcher<Scanner::ImportStats>(this);
        runBusy(importer, tr("Додаю файли в галерею…"));
        auto stop = std::make_shared<std::atomic_bool>(false);
        m_busyDialog->setStopHandler([stop] { *stop = true; });
        connect(importer, &QFutureWatcherBase::finished, this, [this, importer] {
            const Scanner::ImportStats stats = importer->future().resultCount() > 0 ? importer->result()
                                                                                     : Scanner::ImportStats{};
            reloadTags();
            loadPage(0);
            QString message = tr("Скопійовано — %1, дублікатів — %2.").arg(stats.copied).arg(stats.duplicates);
            if (stats.stopped) {
                message.prepend(tr("Додавання перервано. Скопійовані файли залишились у галереї.") + "\n\n");
            }
            if (stats.outOfSpace) {
                message.prepend(tr("На диску галереї закінчилося місце, додавання зупинено. Скопійовані файли "
                                   "залишились у галереї.") + "\n\n");
            }
            if (stats.reserveReached) {
                message.prepend(FreeSpace::reserveStop() + "\n\n");
            }
            if (stats.ignored > 0) {
                message += "\n" + tr("Пропущено службових файлів (Thumbs.db, desktop.ini тощо) — %1.").arg(stats.ignored);
            }
            if (!stats.failed.isEmpty()) {
                message += "\n\n" + tr("Не вдалося скопіювати:\n%1").arg(stats.failed.join('\n'));
            }
            if (!stats.error.isEmpty()) {
                message += "\n\n" + stats.error;
            }
            if (stats.error.isEmpty() && stats.failed.isEmpty() && !stats.reserveReached) {
                QMessageBox::information(this, tr("Додавання в галерею"), message);
            } else {
                QMessageBox::warning(this, tr("Додавання в галерею"), message);
            }
        });
        importer->setFuture(QtConcurrent::run([galleryId, root, items, stop](QPromise<Scanner::ImportStats> &promise) {
            Scanner::importFiles(promise, galleryId, root, items, stop.get());
        }));
    });
    collector->setFuture(QtConcurrent::run([collect = std::move(collect)] {
        Collected collected{collect(), 0};
        for (const Scanner::ImportItem &item : std::as_const(collected.first)) {
            collected.second += QFileInfo(item.source).size();
        }
        return collected;
    }));
}

void MainWindow::downloadFromInternet()
{
    const Gallery *gallery = currentGallery();
    if (isBusy()) {
        return;
    }
    if (!gallery) {
        QMessageBox::information(this, tr("Завантажити з інтернету"), tr("Спершу створи галерею."));
        return;
    }
    DownloadDialog dialog(*gallery, this);
    beginTagDialogSession();
    m_downloadDialog = &dialog;
    if (hidesHiddenTags()) {
        dialog.setConcealedTags(true, Db::hiddenTags(gallery->id));
    }
    dialog.setProtectedTags([this, galleryId = gallery->id] { return protectedTags(galleryId); });
    connect(&dialog, &DownloadDialog::filesAdded, this, [this] {
        reloadTags();
        loadPage(0);
    });
    const qint64 galleryId = gallery->id;
    connect(&dialog, &DownloadDialog::galleryTagsEdited, this,
            [this, &dialog, galleryId](const QHash<QString, TagPlace> &groupChanges, const QStringList &deleted) {
                applyGalleryTagEdits(galleryId, groupChanges, deleted);
                dialog.setConcealedTags(hidesHiddenTags(), Db::hiddenTags(galleryId));
            });
    dialog.exec();
}
