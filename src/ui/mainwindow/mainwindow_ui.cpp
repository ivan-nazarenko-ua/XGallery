#include "./ui_mainwindow.h"

#include "app/i18n.h"
#include "download/downloaddialog.h"
#include "ui/busydialog.h"
#include "ui/collectiondialog.h"
#include "ui/duplicatesdialog.h"
#include "ui/gallerydialog.h"
#include "ui/imagemetadialog.h"
#include "ui/imageviewer.h"
#include "ui/mainwindow/mainwindow.h"
#include "ui/mainwindow/roomcheck.h"
#include "ui/mainwindow/settingskeys.h"
#include "ui/trashprompt.h"
#include "ui/widgets/wrappedtext.h"
#include "ui/widgets/wrappingitemdelegate.h"

#include <QActionGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QSplitter>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrent>

// Building the window and its texts (retranslated on a language switch).

void MainWindow::buildUi()
{
    // Menu. All texts are set in retranslateUi(), so the language can change on the fly.
    m_fileMenu = menuBar()->addMenu(QString());
    m_createGalleryAction = m_fileMenu->addAction(QString(), QKeySequence::New, this, &MainWindow::createGallery);
    m_editGalleryAction = m_fileMenu->addAction(QString(), this, &MainWindow::editGallery);
    m_rescanAction = m_fileMenu->addAction(QString(), QKeySequence(Qt::Key_F5), this, &MainWindow::startRescan);
    m_fileMenu->addSeparator();
    m_addFilesAction = m_fileMenu->addAction(QString(), this, &MainWindow::addFilesToGallery);
    m_addFolderAction = m_fileMenu->addAction(QString(), this, &MainWindow::addFolderToGallery);
    m_downloadAction = m_fileMenu->addAction(QString(), this, &MainWindow::downloadFromInternet);
    m_syncFolderAction = m_fileMenu->addAction(QString(), this, &MainWindow::syncWithFolder);
    m_fileMenu->addSeparator();
    m_duplicatesAction = m_fileMenu->addAction(QString(), this, &MainWindow::findDuplicates);
    m_junkAction = m_fileMenu->addAction(QString(), this, &MainWindow::deleteJunk);
    m_renameCollectionsAction = m_fileMenu->addAction(QString(), this, &MainWindow::renameAllCollections);
    m_fileMenu->addSeparator();
    m_quitAction = m_fileMenu->addAction(QString(), QKeySequence::Quit, this, &QWidget::close);

    m_settingsMenu = menuBar()->addMenu(QString());
    m_keepExtensionAction = m_settingsMenu->addAction(QString());
    m_keepExtensionAction->setCheckable(true);
    m_keepExtensionAction->setChecked(true);
    connect(m_keepExtensionAction, &QAction::triggered, this, [](bool checked) {
        Db::setSetting(SettingsKeys::KeepExtension, checked ? "1" : "0");
    });
    m_followLinksAction = m_settingsMenu->addAction(QString());
    m_followLinksAction->setCheckable(true);
    connect(m_followLinksAction, &QAction::triggered, this, &MainWindow::setFollowFolderLinks);
    m_settingsMenu->setToolTipsVisible(true);

    // "Language" stays in English in every language; each item is in its own language.
    QMenu *languageMenu = menuBar()->addMenu(QStringLiteral("&Language"));
    auto *languageGroup = new QActionGroup(this);
    for (const I18n::Language &language : I18n::languages()) {
        QAction *action = languageMenu->addAction(QIcon(language.flag), language.nativeName);
        action->setCheckable(true);
        action->setChecked(language.code == I18n::current());
        action->setData(language.code);
        languageGroup->addAction(action);
        connect(action, &QAction::triggered, this, [code = language.code] {
            Db::setSetting(I18n::SettingKey, code);
            I18n::apply(code); // every window gets QEvent::LanguageChange
        });
    }

    auto *central = ui->centralwidget;
    auto *mainLayout = new QVBoxLayout(central);

    // Gallery row
    auto *rootRow = new QHBoxLayout;
    m_galleryLabel = new QLabel;
    rootRow->addWidget(m_galleryLabel);
    m_galleryCombo = new QComboBox;
    m_galleryCombo->setMinimumContentsLength(20);
    m_galleryCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    connect(m_galleryCombo, &QComboBox::currentIndexChanged, this, &MainWindow::onGalleryChanged);
    rootRow->addWidget(m_galleryCombo);
    m_createGalleryButton = new QPushButton;
    connect(m_createGalleryButton, &QPushButton::clicked, this, &MainWindow::createGallery);
    rootRow->addWidget(m_createGalleryButton);
    m_editGalleryButton = new QPushButton;
    connect(m_editGalleryButton, &QPushButton::clicked, this, &MainWindow::editGallery);
    rootRow->addWidget(m_editGalleryButton);
    m_rootLabel = new QLabel;
    m_rootLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_rootLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_rootLabel->setIndent(8);
    rootRow->addWidget(m_rootLabel, 1);
    m_rescanButton = new QPushButton;
    connect(m_rescanButton, &QPushButton::clicked, this, &MainWindow::startRescan);
    rootRow->addWidget(m_rescanButton);
    mainLayout->addLayout(rootRow);

    // Search row
    auto *searchRow = new QHBoxLayout;
    m_includeLabel = new QLabel;
    searchRow->addWidget(m_includeLabel);
    m_includeEdit = new QLineEdit;
    m_includeEdit->setClearButtonEnabled(true);
    searchRow->addWidget(m_includeEdit, 1);
    m_exactCheck = new QCheckBox;
    connect(m_exactCheck, &QCheckBox::toggled, this, [this](bool on) { m_excludeEdit->setEnabled(!on); });
    searchRow->addWidget(m_exactCheck);
    m_excludeLabel = new QLabel;
    searchRow->addWidget(m_excludeLabel);
    m_excludeEdit = new QLineEdit;
    m_excludeEdit->setClearButtonEnabled(true);
    searchRow->addWidget(m_excludeEdit, 1);
    m_searchButton = new QPushButton;
    m_searchButton->setDefault(true);
    connect(m_searchButton, &QPushButton::clicked, this, &MainWindow::applySearch);
    connect(m_includeEdit, &QLineEdit::returnPressed, this, &MainWindow::applySearch);
    connect(m_excludeEdit, &QLineEdit::returnPressed, this, &MainWindow::applySearch);
    for (QLineEdit *edit : {m_includeEdit, m_excludeEdit}) {
        connect(edit, &QLineEdit::textChanged, this, [this, edit] { highlightNoTags(edit); });
    }
    searchRow->addWidget(m_searchButton);
    m_clearSearchButton = new QPushButton;
    connect(m_clearSearchButton, &QPushButton::clicked, this, &MainWindow::clearSearch);
    searchRow->addWidget(m_clearSearchButton);
    searchRow->addSpacing(12);
    m_sortLabel = new QLabel;
    searchRow->addWidget(m_sortLabel);
    m_sortCombo = new QComboBox;
    for (Db::SortOrder order : {Db::SortOrder::Classic, Db::SortOrder::NewestFirst, Db::SortOrder::UpdatedFirst,
                                Db::SortOrder::LargestFirst}) {
        m_sortCombo->addItem(QString(), int(order));
    }
    connect(m_sortCombo, &QComboBox::currentIndexChanged, this, [this] {
        Db::setSetting(SettingsKeys::SortOrder, QString::number(m_sortCombo->currentData().toInt()));
        loadPage(0);
    });
    searchRow->addWidget(m_sortCombo);
    mainLayout->addLayout(searchRow);

    // Collection mode: which collection is open, and the way back.
    m_collectionBar = new QWidget;
    auto *collectionRow = new QHBoxLayout(m_collectionBar);
    collectionRow->setContentsMargins(0, 0, 0, 0);
    m_closeCollectionButton = new QPushButton;
    m_closeCollectionButton->setShortcut(QKeySequence(Qt::Key_Escape)); // works only while shown
    connect(m_closeCollectionButton, &QPushButton::clicked, this, &MainWindow::closeCollection);
    collectionRow->addWidget(m_closeCollectionButton);
    m_collectionLabel = new QLabel;
    QFont collectionFont = m_collectionLabel->font();
    collectionFont.setBold(true);
    m_collectionLabel->setFont(collectionFont);
    m_collectionLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_collectionLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_collectionLabel->setIndent(8);
    collectionRow->addWidget(m_collectionLabel, 1);
    m_collectionBar->hide();
    mainLayout->addWidget(m_collectionBar);

    // Tags list | thumbnail grid
    auto *splitter = new QSplitter(Qt::Horizontal);

    m_tagsBox = new QGroupBox;
    auto *tagsLayout = new QVBoxLayout(m_tagsBox);
    m_hideForeignTagsCheck = new QCheckBox;
    connect(m_hideForeignTagsCheck, &QCheckBox::toggled, this, &MainWindow::reloadTags);
    tagsLayout->addWidget(m_hideForeignTagsCheck);
    m_tagFilterEdit = new QLineEdit;
    m_tagFilterEdit->setClearButtonEnabled(true);
    connect(m_tagFilterEdit, &QLineEdit::textChanged, this, &MainWindow::applyTagFilter);
    tagsLayout->addWidget(m_tagFilterEdit);
    m_tagList = new QListWidget;
    // Long names wrap; entries are laid out again whenever the list's width changes.
    m_tagList->setItemDelegate(new WrappingItemDelegate(m_tagList));
    m_tagList->setResizeMode(QListView::Adjust);
    m_tagList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_tagList->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_tagList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) {
        if (item->data(GroupHeaderRole).toBool()) {
            return;
        }
        // Replaces what "Містить" (Contains tags) holds (owner's rule); adding is in the right-click menu.
        m_includeEdit->clear();
        addTagToEdit(m_includeEdit, item->text());
        applySearch();
    });
    connect(m_tagList, &QWidget::customContextMenuRequested, this, &MainWindow::showTagMenu);
    tagsLayout->addWidget(m_tagList);
    splitter->addWidget(m_tagsBox);

    m_gridHost = new QWidget;
    m_gridLayout = new QGridLayout(m_gridHost);
    m_gridLayout->setSpacing(GridSpacing);
    // The grid follows the window (fitGridToSize): its thumbnails never hold the window at their size.
    m_gridLayout->setSizeConstraint(QLayout::SetNoConstraint);
    for (int i = 0; i < pageSize(); ++i) {
        addThumbButton();
    }
    placeThumbButtons();
    {
        const QMargins margins = m_gridLayout->contentsMargins();
        const QSize cell = m_thumbButtons.first()->minimumSize();
        m_gridHost->setMinimumSize(cell.width() + margins.left() + margins.right(),
                                   cell.height() + margins.top() + margins.bottom());
    }
    m_gridHost->installEventFilter(this);
    m_gridReloadTimer.setSingleShot(true);
    m_gridReloadTimer.setInterval(200); // dragging the window edge reloads once, at the end
    connect(&m_gridReloadTimer, &QTimer::timeout, this, [this] { loadPage(m_offset); });
    splitter->addWidget(m_gridHost);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({200, 800});
    mainLayout->addWidget(splitter, 1);

    // Paging row
    auto *pageRow = new QHBoxLayout;
    pageRow->addStretch();
    m_prevButton = new QPushButton;
    connect(m_prevButton, &QPushButton::clicked, this, &MainWindow::showPreviousPage);
    pageRow->addWidget(m_prevButton);
    m_pageLabel = new QLabel;
    m_pageLabel->setMinimumWidth(160);
    m_pageLabel->setAlignment(Qt::AlignCenter);
    pageRow->addWidget(m_pageLabel);
    m_nextButton = new QPushButton;
    connect(m_nextButton, &QPushButton::clicked, this, &MainWindow::showNextPage);
    pageRow->addWidget(m_nextButton);
    pageRow->addSpacing(24);
    // Bulk selection: "select all" takes the whole open collection, "select page" this page,
    // "clear all" clears every page.
    m_selectAllButton = new QPushButton;
    connect(m_selectAllButton, &QPushButton::clicked, this, &MainWindow::selectWholeCollection);
    pageRow->addWidget(m_selectAllButton);
    m_selectPageButton = new QPushButton;
    connect(m_selectPageButton, &QPushButton::clicked, this, [this] {
        for (QCheckBox *box : std::as_const(m_thumbChecks)) {
            if (!box->isHidden()) {
                box->setChecked(true);
            }
        }
    });
    pageRow->addWidget(m_selectPageButton);
    m_clearSelectionButton = new QPushButton;
    connect(m_clearSelectionButton, &QPushButton::clicked, this, &MainWindow::clearSelection);
    pageRow->addWidget(m_clearSelectionButton);
    m_selectionLabel = new QLabel;
    m_selectionLabel->setMinimumWidth(110);
    pageRow->addWidget(m_selectionLabel);
    pageRow->addStretch();
    mainLayout->addLayout(pageRow);

    retranslateUi();
    // Start size and the smallest the window can be made (owner's decision).
    setMinimumSize(800, 400);
    resize(800, 600);
}

// Every fixed text of the main window. Called once from buildUi() and again on every
// language change; texts that depend on data are refreshed by the caller.
void MainWindow::retranslateUi()
{
    m_fileMenu->setTitle(tr("&Файл"));
    m_settingsMenu->setTitle(tr("&Налаштування"));
    m_keepExtensionAction->setText(tr("Зберігати розширення при перейменуванні"));
    m_followLinksAction->setText(tr("Заходити в junction-папки"));
    m_followLinksAction->setToolTip(
        tr("Рескан і «Додати папку» заходять також у junction-папки й символьні посилання на папки.\n"
           "Кожна папка обходиться лише раз, тож зациклення не буде.\n"
           "Якщо зняти галочку, наступний рескан прибере з бази файли, знайдені через такі папки (разом з їхніми тегами).\n"
           "«Видалити сміття» в такі папки не заходить ніколи."));
    m_createGalleryAction->setText(tr("&Створити галерею…"));
    m_editGalleryAction->setText(tr("&Редагувати галерею…"));
    m_rescanAction->setText(tr("Рес&кан"));
    m_addFilesAction->setText(tr("Додати &файли в галерею…"));
    m_addFolderAction->setText(tr("Додати п&апку в галерею…"));
    m_downloadAction->setText(tr("Завантажити з &інтернету…"));
    m_syncFolderAction->setText(tr("Син&хронізувати з папкою…"));
    m_duplicatesAction->setText(tr("Знайти &дублікати…"));
    m_junkAction->setText(tr("Видалити &сміття…"));
    m_renameCollectionsAction->setText(tr("&Перейменувати всі колекції…"));
    m_quitAction->setText(tr("&Вийти"));

    m_galleryLabel->setText(tr("Галерея:"));
    m_createGalleryButton->setText(tr("Створити"));
    m_editGalleryButton->setText(tr("Редагувати"));
    m_rescanButton->setText(tr("Рескан"));
    m_rescanButton->setToolTip(tr("Перечитати папку: додати нові файли, прибрати зниклі (F5)"));

    m_includeLabel->setText(tr("Містить теги:"));
    m_includeEdit->setPlaceholderText(tr("тег1, тег2 (усі одночасно)"));
    m_exactCheck->setText(tr("Жорстко"));
    m_exactCheck->setToolTip(tr("Лише файли, що мають рівно ці теги й жодних інших.\n"
                                "Поле «Не містить» тоді не враховується."));
    m_excludeLabel->setText(tr("Не містить:"));
    m_excludeEdit->setPlaceholderText(tr("тег3, тег4 (жодного з них)"));
    m_searchButton->setText(tr("Шукати"));
    m_clearSearchButton->setText(tr("Скинути"));
    m_sortLabel->setText(tr("Сортування:"));
    const auto setSortText = [this](Db::SortOrder order, const QString &text) {
        m_sortCombo->setItemText(m_sortCombo->findData(int(order)), text);
    };
    setSortText(Db::SortOrder::Classic, tr("Класичне"));
    setSortText(Db::SortOrder::NewestFirst, tr("Спочатку новіші"));
    setSortText(Db::SortOrder::UpdatedFirst, tr("Спочатку оновлені"));
    setSortText(Db::SortOrder::LargestFirst, tr("Спершу більші"));
    m_sortCombo->setToolTip(tr("Порядок знайдених файлів. Колекція стоїть там, де її перший файл.\n"
                               "Класичне: за оцінкою колекції (більші спочатку), потім за ім'ям колекції, потім за її\n"
                               "тегами (за абеткою через «/»); останніми завжди ім'я файлу.\n"
                               "Спочатку новіші: за датою додавання в галерею, потім як класичне.\n"
                               "Спочатку оновлені: за датою останньої зміни колекції (файли в неї додано\n"
                               "чи з неї прибрано, змінено оцінку; ім'я не рахується), потім як класичне.\n"
                               "Спершу більші: за розміром файлу (найбільші спочатку), потім як класичне.\n"
                               "Усередині відкритої колекції файли завжди йдуть за ім'ям."));

    m_tagsBox->setTitle(tr("Теги"));
    m_hideForeignTagsCheck->setText(tr("Сховати чужі теги"));
    m_hideForeignTagsCheck->setToolTip(tr("Показувати лише теги файлів, знайдених останнім пошуком"));
    m_tagFilterEdit->setPlaceholderText(tr("Фільтр тегів…"));
    m_tagFilterEdit->setToolTip(tr("Показувати у списку лише теги, що містять цей текст (регістр не враховується)"));
    m_tagList->setToolTip(tr("Подвійний клік — шукати лише цей тег (замінює вміст «Містить»).\n"
                             "Правий клік — вибрати, куди додати."));
    for (QCheckBox *check : std::as_const(m_thumbChecks)) {
        check->setToolTip(tr("Обрати для групового редагування тегів (правий клік на будь-якому прев'ю)"));
    }
    m_closeCollectionButton->setText(tr("◀ Закрити колекцію"));
    m_closeCollectionButton->setToolTip(tr("Повернутися до списку колекцій (Esc)"));

    m_prevButton->setText(tr("◀ Попередня"));
    m_nextButton->setText(tr("Наступна ▶"));
    m_selectAllButton->setText(tr("Обрати всі"));
    m_selectAllButton->setToolTip(tr("Відмітити всі файли відкритої колекції, на всіх сторінках"));
    m_selectPageButton->setText(tr("Обрати сторінку"));
    m_selectPageButton->setToolTip(tr("Відмітити всі файли на цій сторінці"));
    m_clearSelectionButton->setText(tr("Зняти всі"));
    m_clearSelectionButton->setToolTip(tr("Зняти позначки з усіх файлів на всіх сторінках"));
}
