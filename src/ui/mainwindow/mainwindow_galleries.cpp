#include "download/downloaddialog.h"
#include "scan/scanner.h"
#include "ui/busydialog.h"
#include "ui/collectiondialog.h"
#include "ui/duplicatesdialog.h"
#include "ui/gallerydialog.h"
#include "ui/imagemetadialog.h"
#include "ui/imageviewer.h"
#include "ui/mainwindow/mainwindow.h"
#include "ui/mainwindow/settingskeys.h"
#include "ui/widgets/wrappedtext.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QStatusBar>
#include <QtConcurrent>

// Galleries: switching, creating, editing, rescanning.

const Gallery *MainWindow::currentGallery() const
{
    const int index = m_galleryCombo->currentIndex();
    return index >= 0 && index < m_galleries.size() ? &m_galleries[index] : nullptr;
}

void MainWindow::reloadGalleries(qint64 selectId)
{
    m_galleries = Db::galleries();

    int index = m_galleries.isEmpty() ? -1 : 0;
    {
        const QSignalBlocker blocker(m_galleryCombo);
        m_galleryCombo->clear();
        for (int i = 0; i < m_galleries.size(); ++i) {
            m_galleryCombo->addItem(m_galleries[i].name, m_galleries[i].id);
            if (m_galleries[i].id == selectId) {
                index = i;
            }
        }
        m_galleryCombo->setCurrentIndex(index);
    }
    onGalleryChanged(index);
}

void MainWindow::onGalleryChanged(int index)
{
    Q_UNUSED(index);
    const Gallery *gallery = currentGallery();

    m_galleryCombo->setEnabled(!m_galleries.isEmpty());
    m_editGalleryButton->setEnabled(gallery);
    m_rescanButton->setEnabled(gallery);
    if (gallery) {
        m_rootLabel->setText(QDir::toNativeSeparators(gallery->rootFolder));
        Db::setSetting(SettingsKeys::CurrentGallery, QString::number(gallery->id));
    } else {
        m_rootLabel->setText(tr("Галерей ще немає — натисни «Створити»."));
    }

    m_openCollectionId = 0; // collections belong to their gallery
    updateCollectionModeUi();
    m_includeEdit->clear();
    m_excludeEdit->clear();
    m_exactCheck->setChecked(false);
    m_query = {};
    m_selectedIds.clear(); // the selection belongs to the previous gallery
    reloadTags();
    loadPage(0);
}

void MainWindow::askForRescan(const QString &question)
{
    if (QMessageBox::question(this, tr("Рескан"), question) == QMessageBox::Yes) {
        startRescan();
    }
}

QStringList MainWindow::galleryNamesExcept(qint64 galleryId) const
{
    QStringList names;
    for (const Gallery &g : m_galleries) {
        if (g.id != galleryId) {
            names << g.name;
        }
    }
    return names;
}

void MainWindow::createGallery()
{
    if (isBusy()) {
        return;
    }
    GalleryDialog dialog(Gallery{}, galleryNamesExcept(0), {}, this);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }

    const qint64 id = Db::createGallery({0, dialog.name(), dialog.rootFolder(), dialog.allowUpscale(),
                                         dialog.showHiddenTags()});
    if (id == 0) {
        QMessageBox::warning(this, tr("Помилка БД"), tr("Не вдалося створити галерею:\n%1").arg(Db::lastError()));
        return;
    }
    if (!Db::saveTagGroups(id, dialog.tagGroups())) {
        QMessageBox::warning(this, tr("Помилка БД"), tr("Не вдалося зберегти групи тегів:\n%1").arg(Db::lastError()));
    }
    reloadGalleries(id);
    askForRescan(tr("Галерею «%1» створено. Запустити рескан зараз?").arg(dialog.name()));
}

void MainWindow::editGallery()
{
    const Gallery *current = currentGallery();
    if (isBusy() || !current) {
        return;
    }
    const Gallery original = *current;

    GalleryDialog dialog(original, galleryNamesExcept(original.id), Db::tagGroups(original.id), this);
    m_galleryDialog = &dialog;
    const int result = dialog.exec();
    m_galleryDialog = nullptr;

    if (result == GalleryDialog::DeleteRequested) {
        auto *watcher = new QFutureWatcher<QString>(this);
        runBusy(watcher, tr("Видаляю галерею «%1»…").arg(original.name));
        connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, original] {
            const QString error = watcher->result();
            reloadGalleries(0);
            if (error.isEmpty()) {
                statusBar()->showMessage(tr("Галерею «%1» видалено. Файли на диску не змінювались.").arg(original.name));
            } else {
                QMessageBox::warning(this, tr("Помилка БД"), tr("Не вдалося видалити галерею:\n%1").arg(error));
            }
        });
        const qint64 id = original.id;
        watcher->setFuture(QtConcurrent::run([id] {
            const QString connection = QStringLiteral("xgallery_delete");
            QString error;
            {
                QSqlDatabase db = Db::open(connection);
                if (!db.isOpen() || !Db::deleteGallery(db, id)) {
                    error = Db::lastError();
                }
            }
            Db::close(connection);
            return error;
        }));
        return;
    }
    if (result != QDialog::Accepted) {
        return;
    }

    Gallery updated = original;
    updated.name = dialog.name();
    updated.rootFolder = dialog.rootFolder();
    updated.allowUpscale = dialog.allowUpscale();
    updated.showHiddenTags = dialog.showHiddenTags();
    // F12 may have switched it while the dialog was open: the stored value is the one to compare with.
    const bool modeChanged = updated.showHiddenTags != current->showHiddenTags;
    if (!Db::updateGallery(updated)) {
        QMessageBox::warning(this, tr("Помилка БД"), tr("Не вдалося зберегти галерею:\n%1").arg(Db::lastError()));
        return;
    }
    if (!Db::saveTagGroups(updated.id, dialog.tagGroups())) {
        QMessageBox::warning(this, tr("Помилка БД"), tr("Не вдалося зберегти групи тегів:\n%1").arg(Db::lastError()));
    }
    reloadGalleries(updated.id);
    if (modeChanged) {
        showTagModeMessage(updated.showHiddenTags);
    }
    if (QDir(updated.rootFolder) != QDir(original.rootFolder)) {
        askForRescan(tr("Кореневу папку змінено. Запустити рескан зараз?\n\n"
                        "Записи про файли, яких немає в новій папці, буде прибрано з бази."));
    }
}

void MainWindow::startRescan()
{
    const Gallery *gallery = currentGallery();
    if (isBusy() || !gallery) {
        return;
    }
    if (!QFileInfo(gallery->rootFolder).isDir()) {
        QMessageBox::warning(this, tr("Рескан"),
                             tr("Папка недоступна:\n%1").arg(QDir::toNativeSeparators(gallery->rootFolder)));
        return;
    }

    runRescan(*gallery, [this](const ScanStats &stats) {
        if (!stats.error.isEmpty()) {
            QMessageBox::warning(this, tr("Рескан"), tr("Рескан не вдався:\n%1").arg(stats.error));
            return;
        }
        QString message = tr("Додано: %1, переміщено: %2, оновлено: %3, видалено: %4, без змін: %5")
                              .arg(stats.added).arg(stats.moved).arg(stats.updated).arg(stats.removed)
                              .arg(stats.unchanged);
        if (stats.failed > 0) {
            message += tr(", не вдалося прочитати: %1").arg(stats.failed);
        }
        statusBar()->showMessage(tr("Рескан завершено. ") + message);
    });
}

void MainWindow::runRescan(const Gallery &gallery, const std::function<void(const ScanStats &)> &done)
{
    auto *watcher = new QFutureWatcher<ScanStats>(this);
    runBusy(watcher, tr("Рескан…"));
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, done] {
        const ScanStats stats = watcher->future().resultCount() > 0 ? watcher->result() : ScanStats{};
        reloadTags();
        loadPage(0);
        done(stats);
    });

    const qint64 galleryId = gallery.id;
    const QString root = gallery.rootFolder;
    const bool followLinks = m_followLinksAction->isChecked();
    watcher->setFuture(QtConcurrent::run([galleryId, root, followLinks](QPromise<ScanStats> &promise) {
        Scanner::rescan(promise, galleryId, root, followLinks);
    }));
}
