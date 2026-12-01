#include "download/downloaddialog.h"
#include "ui/busydialog.h"
#include "ui/duplicatesdialog.h"
#include "ui/gallerydialog.h"
#include "ui/imagemetadialog.h"
#include "ui/imageviewer.h"
#include "ui/mainwindow/mainwindow.h"
#include "ui/widgets/wrappedtext.h"

#include <QCheckBox>
#include <QLabel>
#include <QPushButton>
#include <QtConcurrent>

#include <algorithm>

// The bulk-edit selection of files inside a collection.

void MainWindow::clearSelection()
{
    m_selectedIds.clear();
    for (QCheckBox *box : std::as_const(m_thumbChecks)) {
        const QSignalBlocker blocker(box);
        box->setChecked(false);
    }
    updateSelectionUi();
}

void MainWindow::selectWholeCollection()
{
    for (qint64 id : std::as_const(m_selectableIds)) {
        m_selectedIds.insert(id);
    }
    for (int i = 0; i < m_thumbChecks.size() && i < m_pageRecords.size(); ++i) {
        QCheckBox *box = m_thumbChecks[i];
        const QSignalBlocker blocker(box); // the ids are in the set already
        box->setChecked(!box->isHidden() && m_selectedIds.contains(m_pageRecords[i].id));
    }
    updateSelectionUi();
}

void MainWindow::updateSelectionUi()
{
    bool anyOnPage = false;
    bool allOnPage = true;
    for (QCheckBox *box : std::as_const(m_thumbChecks)) {
        if (box->isHidden()) {
            continue;
        }
        anyOnPage = true;
        allOnPage = allOnPage && box->isChecked();
    }
    m_selectPageButton->setEnabled(anyOnPage && !allOnPage);
    m_selectAllButton->setEnabled(std::any_of(m_selectableIds.cbegin(), m_selectableIds.cend(),
                                              [this](qint64 id) { return !m_selectedIds.contains(id); }));
    m_clearSelectionButton->setEnabled(!m_selectedIds.isEmpty());
    m_selectionLabel->setText(m_selectedIds.isEmpty() ? QString()
                                                      : tr("Обрано: %1").arg(m_selectedIds.size()));
}
