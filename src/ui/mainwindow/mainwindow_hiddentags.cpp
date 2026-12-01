#include "download/downloaddialog.h"
#include "ui/gallerydialog.h"
#include "ui/imagemetadialog.h"
#include "ui/mainwindow/mainwindow.h"
#include "ui/widgets/wrappedtext.h"

#include <QApplication>
#include <QComboBox>
#include <QMessageBox>
#include <QStatusBar>
#include <QtConcurrent>

// Hidden tags: the "Show hidden tags" switch (F12) and what it protects.

bool MainWindow::hidesHiddenTags() const
{
    const Gallery *gallery = currentGallery();
    return gallery && !gallery->showHiddenTags;
}

QStringList MainWindow::protectedTags(qint64 galleryId) const
{
    if (!hidesHiddenTags()) {
        return {};
    }
    QStringList tags = Db::hiddenTags(galleryId);
    tags.removeIf([this](const QString &tag) { return m_madeHidden.contains(tag); });
    return tags;
}

void MainWindow::beginTagDialogSession()
{
    m_madeHidden.clear();
}

void MainWindow::toggleShowHiddenTags()
{
    if (isBusy()) {
        // A job's own DB writes must not wait for this one: switched once it is done (endBusy).
        m_toggleHiddenPending = !m_toggleHiddenPending;
        return;
    }
    const Gallery *gallery = currentGallery();
    if (gallery) {
        setShowHiddenTags(!gallery->showHiddenTags);
    }
}

void MainWindow::showTagModeMessage(bool showHidden)
{
    statusBar()->showMessage(showHidden ? tr("Режим: всі теги") : tr("Режим: звичайні теги"), 5000);
}

void MainWindow::setShowHiddenTags(bool show)
{
    const int index = m_galleryCombo->currentIndex();
    if (index < 0 || index >= m_galleries.size()) {
        return;
    }
    Gallery &gallery = m_galleries[index];
    if (gallery.showHiddenTags != show) {
        if (!Db::setShowHiddenTags(gallery.id, show)) {
            QMessageBox::warning(QApplication::activeWindow(), tr("Помилка БД"),
                                 tr("Не вдалося зберегти параметр галереї:\n%1").arg(Db::lastError()));
            return;
        }
        gallery.showHiddenTags = show;
    }
    if (m_galleryDialog) {
        m_galleryDialog->setShowHiddenTags(show); // its Save must not switch it back
    }
    const QStringList hidden = Db::hiddenTags(gallery.id);
    if (m_metaDialog) {
        m_metaDialog->setGalleryTags(Db::shownTagSections(gallery.id, Db::allTags(gallery.id)));
        m_metaDialog->setConcealedTags(!show, hidden);
    }
    if (m_downloadDialog) {
        m_downloadDialog->setConcealedTags(!show, hidden);
    }
    showTagModeMessage(show);
    reloadTags();
    loadPage(m_offset); // an open collection of hidden files closes there
}
