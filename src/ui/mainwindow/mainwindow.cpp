#include "ui/mainwindow/mainwindow.h"
#include "./ui_mainwindow.h"

#include "core/thumbcache.h"
#include "download/downloaddialog.h"
#include "ui/busydialog.h"
#include "ui/collectiondialog.h"
#include "ui/duplicatesdialog.h"
#include "ui/gallerydialog.h"
#include "ui/imagemetadialog.h"
#include "ui/imageviewer.h"
#include "ui/mainwindow/settingskeys.h"
#include "ui/trashprompt.h"
#include "ui/widgets/wrappedtext.h"

#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QDir>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QResizeEvent>
#include <QtConcurrent>

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
    , ui(new Ui::MainWindow)
    , m_busyDialog(new BusyDialog(this))
{
    ui->setupUi(this);
    // Mode in the title, so two running copies (portable and installed) can be told apart.
    setWindowTitle(Db::isPortable() ? "XGallery [Portable]" : "XGallery [Full]");

    m_busyShowTimer.setSingleShot(true);
    m_busyShowTimer.setInterval(250); // don't flash the dialog for very short jobs
    connect(&m_busyShowTimer, &QTimer::timeout, m_busyDialog, &QDialog::show);

    buildUi();
    // F12 switches hidden tags in every window of the program, modal dialogs included
    // (a QShortcut would not fire while a modal dialog shadows the main window).
    qApp->installEventFilter(this);

    if (!Db::open(Db::MainConnection).isOpen()) {
        QMessageBox::critical(this, tr("Помилка БД"),
                              tr("Не вдалося відкрити базу даних %1:\n%2")
                                  .arg(QDir::toNativeSeparators(Db::databasePath()), Db::lastError()));
        return;
    }

    Db::makeRootsPortable();
    // An older version may have changed files in this DB without knowing collections.
    if (!Db::repairCollections()) {
        QMessageBox::warning(this, tr("Помилка БД"),
                             tr("Не вдалося привести колекції до ладу:\n%1\n\nЗроби рескан.").arg(Db::lastError()));
    }
    ThumbCache::init();
    m_keepExtensionAction->setChecked(Db::setting(SettingsKeys::KeepExtension) != "0");
    m_followLinksAction->setChecked(Db::setting(SettingsKeys::FollowFolderLinks) == "1");
    {
        const QSignalBlocker blocker(m_sortCombo);
        const int saved = m_sortCombo->findData(Db::setting(SettingsKeys::SortOrder).toInt());
        m_sortCombo->setCurrentIndex(qMax(0, saved));
    }
    reloadGalleries(Db::setting(SettingsKeys::CurrentGallery).toLongLong());
    statusBar()->showMessage((Db::isPortable() ? tr("Портабл-режим. ") : QString())
                                 + tr("База даних: %1").arg(QDir::toNativeSeparators(Db::databasePath())),
                             10000);
}

MainWindow::~MainWindow()
{
    delete ui;
}

void MainWindow::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::LanguageChange && m_fileMenu) {
        retranslateUi();
        // Texts built from data: gallery root line, tag list ("<без тегів>" (<no tags>)), page label, tooltips.
        if (const Gallery *gallery = currentGallery()) {
            m_rootLabel->setText(QDir::toNativeSeparators(gallery->rootFolder));
        } else {
            m_rootLabel->setText(tr("Галерей ще немає — натисни «Створити»."));
        }
        m_includeEdit->setText(tagsText(m_query.include, m_query.onlyUntagged));
        m_excludeEdit->setText(tagsText(m_query.exclude, m_query.skipUntagged));
        reloadTags();
        refreshPageTexts();
        updateSelectionUi();
    }
    QMainWindow::changeEvent(event);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (isBusy()) {
        event->ignore(); // a background job still uses the DB
        return;
    }
    // Open viewers may hold an unsaved rotation: let them ask first; "Cancel" keeps the program open.
    for (ImageViewer *viewer : findChildren<ImageViewer *>(Qt::FindDirectChildrenOnly)) {
        if (!viewer->close()) {
            event->ignore();
            return;
        }
    }
    QMainWindow::closeEvent(event);
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::KeyPress) {
        const auto *key = static_cast<QKeyEvent *>(event);
        if (key->key() == Qt::Key_F12 && key->modifiers() == Qt::NoModifier) {
            if (!key->isAutoRepeat()) {
                toggleShowHiddenTags();
            }
            return true;
        }
    }
    if (watched == m_gridHost && event->type() == QEvent::Resize) {
        fitGridToSize();
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QMainWindow::resizeEvent(event);
    updatePageLabel();
}

void MainWindow::runBusy(QFutureWatcherBase *watcher, const QString &text)
{
    beginBusy(text);
    connect(watcher, &QFutureWatcherBase::progressRangeChanged, m_busyDialog, &BusyDialog::setRange);
    connect(watcher, &QFutureWatcherBase::progressValueChanged, m_busyDialog, &BusyDialog::setValue);
    connect(watcher, &QFutureWatcherBase::progressTextChanged, m_busyDialog, &BusyDialog::setText);
    // Must be connected before the caller's own finished-handler, so the UI is unlocked
    // by the time that handler runs (it may start another job).
    connect(watcher, &QFutureWatcherBase::finished, this, &MainWindow::endBusy);
    connect(watcher, &QFutureWatcherBase::finished, watcher, &QObject::deleteLater);
}

void MainWindow::beginBusy(const QString &text)
{
    if (m_busyDepth++ > 0) {
        return;
    }
    m_busyDialog->setText(text);
    m_busyDialog->setRange(0, 0);
    m_busyDialog->setStopHandler({}); // a job that can stop says so after runBusy
    m_busyDialog->setSpinning(false);
    ui->centralwidget->setEnabled(false);
    menuBar()->setEnabled(false);
    QApplication::setOverrideCursor(Qt::WaitCursor);
    m_busyShowTimer.start();
}

void MainWindow::endBusy()
{
    if (m_busyDepth == 0) {
        return;
    }
    --m_busyDepth;
    if (m_busyDepth > 0) {
        return;
    }
    m_busyShowTimer.stop();
    m_busyDialog->hide();
    ui->centralwidget->setEnabled(true);
    menuBar()->setEnabled(true);
    QApplication::restoreOverrideCursor();
    if (m_toggleHiddenPending) {
        // After the job's own finished handler (which may start the next job: then it waits for that one).
        QTimer::singleShot(0, this, [this] {
            if (!m_toggleHiddenPending || isBusy()) {
                return;
            }
            m_toggleHiddenPending = false;
            toggleShowHiddenTags();
        });
    }
}
