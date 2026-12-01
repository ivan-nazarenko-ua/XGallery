#include "core/mediafiles.h"
#include "core/thumbcache.h"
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

#include <QCheckBox>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QStatusBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrent>

// The thumbnail grid: its size, pages and what a page shows.

QString MainWindow::absolutePath(const QString &relativePath) const
{
    const Gallery *gallery = currentGallery();
    return gallery ? QDir(gallery->rootFolder).filePath(relativePath) : QString();
}

void MainWindow::showPreviousPage()
{
    if (m_offset > 0) {
        loadPage(qMax(0, m_offset - pageSize()));
    }
}

void MainWindow::showNextPage()
{
    if (m_offset + pageSize() < m_totalCount) {
        loadPage(m_offset + pageSize());
    }
}

void MainWindow::addThumbButton()
{
    const int i = int(m_thumbButtons.size());
    auto *button = new QToolButton(m_gridHost);
    button->setIconSize(QSize(ThumbnailSize, ThumbnailSize));
    button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    button->setAutoRaise(true);
    button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    button->setMinimumSize(ThumbnailSize + 16, ThumbnailSize + 32);
    button->setEnabled(false);
    connect(button, &QToolButton::clicked, this, [this, i] { openThumbnail(i); });
    button->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(button, &QWidget::customContextMenuRequested, this, [this, i] { editImageMeta(i); });
    m_thumbButtons << button;

    // Selection for bulk tag editing; it is kept by image id across pages and searches.
    auto *check = new QCheckBox(button);
    check->setStyleSheet("QCheckBox { background-color: rgba(255, 255, 255, 200); border-radius: 3px;"
                         " padding: 2px; }");
    check->move(4, 4);
    check->hide();
    connect(check, &QCheckBox::toggled, this, [this, i](bool on) {
        if (!inCollection() || i >= m_pageRecords.size()) {
            return;
        }
        if (on) {
            m_selectedIds.insert(m_pageRecords[i].id);
        } else {
            m_selectedIds.remove(m_pageRecords[i].id);
        }
        updateSelectionUi();
    });
    m_thumbChecks << check;
}

// Puts the first pageSize() thumbnails into the grid; the rest (made for a bigger window) wait hidden.
void MainWindow::placeThumbButtons()
{
    for (QToolButton *button : std::as_const(m_thumbButtons)) {
        m_gridLayout->removeWidget(button);
    }
    for (int i = 0; i < m_thumbButtons.size(); ++i) {
        QToolButton *button = m_thumbButtons[i];
        if (i < pageSize()) {
            m_gridLayout->addWidget(button, i / m_gridColumns, i % m_gridColumns);
            button->show();
        } else {
            // Empty, so that it shows nothing stale when the grid grows again before the reload.
            button->hide();
            button->setEnabled(false);
            button->setIcon(QIcon());
            button->setText(QString());
            button->setToolTip(QString());
            m_thumbChecks[i]->hide();
        }
    }
}

void MainWindow::fitGridToSize()
{
    const QMargins margins = m_gridLayout->contentsMargins();
    const QSize cell = m_thumbButtons.first()->minimumSize();
    const int width = m_gridHost->width() - margins.left() - margins.right();
    const int height = m_gridHost->height() - margins.top() - margins.bottom();
    const int columns = qMax(1, (width + GridSpacing) / (cell.width() + GridSpacing));
    const int rows = qMax(1, (height + GridSpacing) / (cell.height() + GridSpacing));
    if (columns == m_gridColumns && rows == m_gridRows) {
        return;
    }
    m_gridColumns = columns;
    m_gridRows = rows;
    while (m_thumbButtons.size() < pageSize()) {
        addThumbButton();
    }
    placeThumbButtons();
    // The top-left item stays where it is: the page now starts at it, whatever its number.
    m_gridReloadTimer.start();
}

void MainWindow::loadPage(int offset)
{
    if (isBusy()) {
        // E.g. a viewer saved a rotation while the metadata dialog was closing, and the thumbnails
        // it asked for are still loading: the page is loaded again once they are there.
        m_reloadPending = true;
        return;
    }
    m_reloadPending = false;

    const Gallery *gallery = currentGallery();
    const qint64 galleryId = gallery ? gallery->id : 0;
    if (inCollection()) {
        // Tag edits may have moved the collection to other tags (it follows them) or emptied it.
        m_openCollection = Db::collection(galleryId, m_openCollectionId);
        if (m_openCollection.id == 0) {
            statusBar()->showMessage(tr("Колекції більше немає: її файли перейшли в інші колекції або видалені."),
                                     8000);
            m_openCollectionId = 0;
            updateCollectionModeUi();
            offset = m_collectionsOffset;
        }
    }

    m_offset = qMax(0, offset);
    QList<QPair<QString, QString>> paths; // what the thumbnails show: absolute path, sha256
    if (inCollection()) {
        m_pageCollections.clear();
        // Inside a collection files always go by name: Classic, whose collection keys are equal here.
        m_pageRecords = Db::searchImages(galleryId, collectionQuery(), m_offset, pageSize(), &m_totalCount,
                                         Db::SortOrder::Classic);
        m_totalFiles = m_totalCount;
        if (m_totalCount == 0 && hidesHiddenTags()) {
            // Its files have a hidden tag (F12, or a tag just hidden): back to the collection list, no word why.
            m_openCollectionId = 0;
            updateCollectionModeUi();
            loadPage(m_collectionsOffset);
            return;
        }
        for (const ImageRecord &rec : std::as_const(m_pageRecords)) {
            paths.append({absolutePath(rec.relativePath), rec.sha256});
        }
        // For "select all": the files of every page that get a checkbox.
        m_selectableIds.clear();
        const QList<ImageRecord> all = Db::searchImages(galleryId, collectionQuery(), 0, -1, nullptr,
                                                        Db::SortOrder::Classic);
        for (const ImageRecord &rec : all) {
            if (MediaFiles::kindOf(rec.relativePath) != MediaFiles::Kind::Other) {
                m_selectableIds << rec.id;
            }
        }
    } else {
        m_pageRecords.clear();
        m_selectableIds.clear();
        m_pageCollections = Db::searchCollections(galleryId, searchQuery(), m_offset, pageSize(), &m_totalCount,
                                                  &m_totalFiles, sortOrder());
        for (const CollectionRecord &collection : std::as_const(m_pageCollections)) {
            paths.append({absolutePath(collection.coverPath), collection.coverSha256});
        }
    }
    if (paths.isEmpty() && m_offset > 0 && m_totalCount > 0) {
        // The list got shorter (e.g. after editing tags): show its last page.
        loadPage((m_totalCount - 1) / pageSize() * pageSize());
        return;
    }

    m_prevButton->setEnabled(m_offset > 0);
    m_nextButton->setEnabled(m_offset + pageSize() < m_totalCount);

    for (int i = 0; i < m_thumbButtons.size(); ++i) {
        QToolButton *button = m_thumbButtons[i];
        button->setIcon(QIcon());
        button->setEnabled(i < paths.size());
        // Selection checkboxes: files only (not "other" files), not collections.
        QCheckBox *check = m_thumbChecks[i];
        const bool file = i < m_pageRecords.size();
        {
            const QSignalBlocker blocker(check); // just showing the stored selection
            check->setChecked(file && m_selectedIds.contains(m_pageRecords[i].id));
        }
        check->setVisible(file && MediaFiles::kindOf(m_pageRecords[i].relativePath) != MediaFiles::Kind::Other);
    }
    refreshPageTexts();
    updateSelectionUi();

    if (paths.isEmpty()) {
        return;
    }

    auto *watcher = new QFutureWatcher<QImage>(this);
    runBusy(watcher, tr("Завантажую прев'юшки…"));
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        const QList<QImage> images = watcher->future().results();
        for (int i = 0; i < images.size() && i < m_thumbButtons.size(); ++i) {
            if (!images[i].isNull()) {
                m_thumbButtons[i]->setIcon(QIcon(QPixmap::fromImage(images[i])));
            } else if (inCollection()) { // a collection keeps its name under an empty cover
                m_thumbButtons[i]->setText(tr("(не читається)"));
            }
        }
        if (m_reloadPending) { // asked for while these were loading: the page may be out of date
            loadPage(m_offset);
        }
    });
    watcher->setFuture(QtConcurrent::mapped(std::move(paths), [](const QPair<QString, QString> &file) {
        return ThumbCache::thumbnail(file.first, file.second, ThumbnailSize);
    }));
}

void MainWindow::updatePageLabel()
{
    const bool compact = width() < CompactWidth;
    m_pageLabel->setText(compact ? m_pageTextShort : m_pageTextFull);
    m_pageLabel->setToolTip(compact ? m_pageCounts : QString());
}

// Page label and the name/tooltip of every thumbnail (no reloading of the pictures).
void MainWindow::refreshPageTexts()
{
    // Pages run both ways from the top-left item, so the first one may be shorter.
    const int size = pageSize();
    const int pagesBefore = (m_offset + size - 1) / size;
    const int pageCount = qMax(pagesBefore + 1, pagesBefore + (m_totalCount - m_offset + size - 1) / size);
    const int pageNumber = pagesBefore + 1;
    m_pageTextShort = tr("Сторінка %1 з %2").arg(pageNumber).arg(pageCount);
    if (inCollection()) {
        m_pageTextFull = tr("Сторінка %1 з %2 (%3 зобр.)").arg(pageNumber).arg(pageCount).arg(m_totalCount);
        m_pageCounts = tr("%1 зобр.").arg(m_totalCount);
        m_collectionLabel->setText(tr("Колекція «%1» · оцінка %2 · файлів: %3")
                                       .arg(collectionDisplayName(m_openCollection),
                                            QString::number(m_openCollection.rating),
                                            QString::number(m_openCollection.fileCount)));
        m_collectionLabel->setToolTip(m_openCollection.virtualPath);
    } else {
        m_pageTextFull = tr("Сторінка %1 з %2 (колекцій: %3, файлів: %4)")
                             .arg(pageNumber).arg(pageCount).arg(m_totalCount).arg(m_totalFiles);
        m_pageCounts = tr("колекцій: %1, файлів: %2").arg(m_totalCount).arg(m_totalFiles);
    }
    updatePageLabel();
    for (int i = 0; i < m_thumbButtons.size(); ++i) {
        QToolButton *button = m_thumbButtons[i];
        if (i < m_pageCollections.size()) {
            const CollectionRecord &collection = m_pageCollections[i];
            const QString name = collectionDisplayName(collection);
            button->setText(button->fontMetrics().elidedText(name, Qt::ElideMiddle, ThumbnailSize));
            button->setToolTip(tr("Колекція «%1»").arg(name) + "\n"
                               + tr("Теги: ") + collection.virtualPath + "\n"
                               + tr("Оцінка: ") + QString::number(collection.rating) + "\n"
                               + tr("Файлів: ") + QString::number(collection.fileCount) + "\n\n"
                               + tr("Клік — відкрити колекцію, правий клік — властивості колекції"));
        } else if (i < m_pageRecords.size()) {
            const ImageRecord &rec = m_pageRecords[i];
            const QString name = QFileInfo(rec.relativePath).fileName();
            button->setText(button->fontMetrics().elidedText(name, Qt::ElideMiddle, ThumbnailSize));
            QString hint;
            switch (MediaFiles::kindOf(rec.relativePath)) {
            case MediaFiles::Kind::Image:
                hint = tr("Клік — відкрити, правий клік — редагувати");
                break;
            case MediaFiles::Kind::Video:
                hint = tr("Клік — відкрити в програмі для відео, правий клік — редагувати");
                break;
            case MediaFiles::Kind::Other:
                break;
            }
            button->setToolTip(QDir::toNativeSeparators(rec.relativePath) + "\n"
                               + tr("Розмір: ") + QLocale().formattedDataSize(rec.size) + "\n"
                               + tr("Теги: ") + Db::tagsForImage(rec.id).join(", ")
                               + (hint.isEmpty() ? QString() : "\n\n" + hint));
        } else {
            button->setText(QString());
            button->setToolTip(QString());
        }
    }
}
