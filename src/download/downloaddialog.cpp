#include "download/downloaddialog.h"

#include "ui/tagpickerdialog.h"
#include "ui/widgets/busyspinner.h"

#include <QAction>
#include <QComboBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
#include <QShortcut>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QtConcurrent>

#include <algorithm>

namespace {

const char RootFolderKey[] = "download_root_folder";         // per gallery: the root folder last chosen

} // namespace

DownloadDialog::DownloadDialog(const Gallery &gallery, QWidget *parent)
    : QDialog(parent)
    , m_gallery(gallery)
    , m_profileList(new QListWidget(this))
    , m_profileNameEdit(new QLineEdit(this))
    , m_userAgentEdit(new QLineEdit(this))
    , m_pageModeRadio(new QRadioButton(tr("Завантажити сторінку"), this))
    , m_filesModeRadio(new QRadioButton(tr("Завантажити файли зі сторінки"), this))
    , m_filesOptions(new QWidget(this))
    , m_tagCombo(new QComboBox(this))
    , m_sourceEdit(new QLineEdit(this))
    , m_classesEdit(new QLineEdit(this))
    , m_attributesTable(new QTableWidget(0, 2, this))
    , m_attemptsSpin(new QSpinBox(this))
    , m_urlEdit(new QLineEdit(this))
    , m_userEdit(new QLineEdit(this))
    , m_passwordEdit(new QLineEdit(this))
    , m_tokenEdit(new QLineEdit(this))
    , m_tagList(new QListWidget(this))
    , m_removeTagButton(new QPushButton(tr("Видалити тег"), this))
    , m_folderCombo(new QComboBox(this))
    , m_profileTab(new QWidget(this))
    , m_form(new QWidget(this))
    , m_progress(new QProgressBar(this))
    , m_spinner(new BusySpinner(this))
    , m_statusLabel(new QLabel(this))
    , m_startButton(new QPushButton(this))
    , m_fetcher(new HttpFetcher(this))
{
    setWindowTitle(tr("Завантаження з інтернету — %1").arg(gallery.name));
    setMinimumWidth(680);

    // --- Profiles (as PuTTY's saved sessions) ---
    auto *profilesBox = new QGroupBox(tr("Профілі"), m_profileTab);
    m_profileNameEdit->setPlaceholderText(tr("назва профілю"));
    m_profileList->setMaximumHeight(90);
    // Selection, not the current item: on focus-in the list makes its first row current without selecting it,
    // which must not look like a chosen profile.
    connect(m_profileList, &QListWidget::itemSelectionChanged, this, [this] {
        if (const QListWidgetItem *item = selectedProfileItem()) {
            m_profileNameEdit->setText(item->text());
        }
    });
    connect(m_profileList, &QListWidget::itemDoubleClicked, this, &DownloadDialog::loadSelectedProfile);
    auto *loadButton = new QPushButton(tr("Відкрити"), profilesBox);
    loadButton->setToolTip(tr("Заповнити поля обраним профілем (або подвійний клік по ньому)"));
    auto *saveButton = new QPushButton(tr("Зберегти"), profilesBox);
    saveButton->setToolTip(tr("Зберегти поля профілю під назвою з поля вище"));
    auto *deleteButton = new QPushButton(tr("Видалити"), profilesBox);
    auto *exportButton = new QPushButton(tr("Експорт…"), profilesBox);
    exportButton->setToolTip(tr("Зберегти всі профілі в JSON-файл"));
    auto *importButton = new QPushButton(tr("Імпорт…"), profilesBox);
    importButton->setToolTip(tr("Додати профілі з JSON-файлу (профілі з тими самими назвами буде замінено)"));
    connect(loadButton, &QPushButton::clicked, this, &DownloadDialog::loadSelectedProfile);
    connect(saveButton, &QPushButton::clicked, this, &DownloadDialog::saveProfile);
    connect(deleteButton, &QPushButton::clicked, this, &DownloadDialog::deleteProfile);
    connect(exportButton, &QPushButton::clicked, this, &DownloadDialog::exportProfiles);
    connect(importButton, &QPushButton::clicked, this, &DownloadDialog::importProfiles);
    auto *profileColumn = new QVBoxLayout;
    profileColumn->addWidget(m_profileNameEdit);
    profileColumn->addWidget(m_profileList);
    auto *profileButtons = new QVBoxLayout;
    profileButtons->addWidget(loadButton);
    profileButtons->addWidget(saveButton);
    profileButtons->addWidget(deleteButton);
    profileButtons->addSpacing(8);
    profileButtons->addWidget(exportButton);
    profileButtons->addWidget(importButton);
    profileButtons->addStretch(1);
    auto *profilesLayout = new QHBoxLayout(profilesBox);
    profilesLayout->addLayout(profileColumn, 1);
    profilesLayout->addLayout(profileButtons);

    // --- Profile fields ---
    auto *settingsBox = new QGroupBox(tr("Налаштування профілю"), m_profileTab);
    m_userAgentEdit->setPlaceholderText(tr("порожньо — стандартний"));
    m_filesModeRadio->setChecked(true);
    connect(m_pageModeRadio, &QRadioButton::toggled, this, &DownloadDialog::updateModeUi);
    auto *modeRow = new QHBoxLayout;
    modeRow->addWidget(m_pageModeRadio);
    modeRow->addWidget(m_filesModeRadio);
    modeRow->addStretch(1);

    m_tagCombo->addItem(tr("будь-який"), int(DownloadProfile::Tag::Any));
    m_tagCombo->addItem(QStringLiteral("img"), int(DownloadProfile::Tag::Img));
    m_tagCombo->addItem(QStringLiteral("a"), int(DownloadProfile::Tag::A));
    m_sourceEdit->setPlaceholderText(tr("ім'я атрибута, напр. src чи href; порожньо — вміст тегу"));
    m_classesEdit->setPlaceholderText(tr("класи через пробіл; порожньо — будь-які"));
    m_attributesTable->setHorizontalHeaderLabels({tr("Атрибут"), tr("Значення")});
    m_attributesTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_attributesTable->verticalHeader()->hide();
    m_attributesTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_attributesTable->setMaximumHeight(100);
    m_attributesTable->setToolTip(tr("Тег має мати кожен з цих атрибутів саме з таким значенням (регістр не важить)"));
    auto *addAttributeButton = new QPushButton(tr("Додати атрибут"), m_filesOptions);
    auto *removeAttributeButton = new QPushButton(tr("Видалити атрибут"), m_filesOptions);
    connect(addAttributeButton, &QPushButton::clicked, this, [this] {
        addAttributeRow(QString(), QString());
        const int row = m_attributesTable->rowCount() - 1;
        m_attributesTable->setCurrentCell(row, 0);
        m_attributesTable->editItem(m_attributesTable->item(row, 0));
    });
    connect(removeAttributeButton, &QPushButton::clicked, this, [this] {
        QList<int> rows;
        const auto ranges = m_attributesTable->selectedRanges();
        for (const QTableWidgetSelectionRange &range : ranges) {
            for (int row = range.topRow(); row <= range.bottomRow(); ++row) {
                rows << row;
            }
        }
        if (rows.isEmpty() && m_attributesTable->currentRow() >= 0) {
            rows << m_attributesTable->currentRow();
        }
        std::sort(rows.begin(), rows.end(), std::greater<int>());
        rows.erase(std::unique(rows.begin(), rows.end()), rows.end());
        for (const int row : std::as_const(rows)) {
            m_attributesTable->removeRow(row);
        }
        // The row now in the place of the (first) removed one is selected, the last one if the end was removed.
        if (!rows.isEmpty() && m_attributesTable->rowCount() > 0) {
            const int row = qMin(rows.last(), m_attributesTable->rowCount() - 1); // rows: highest first
            m_attributesTable->setCurrentCell(row, 0);
            m_attributesTable->selectRow(row);
        }
    });
    auto *attributeButtons = new QHBoxLayout;
    attributeButtons->addWidget(addAttributeButton);
    attributeButtons->addWidget(removeAttributeButton);
    attributeButtons->addStretch(1);
    auto *attributesColumn = new QVBoxLayout;
    attributesColumn->setContentsMargins(0, 0, 0, 0);
    attributesColumn->addWidget(m_attributesTable);
    attributesColumn->addLayout(attributeButtons);

    auto *filesForm = new QFormLayout(m_filesOptions);
    filesForm->setContentsMargins(0, 0, 0, 0);
    filesForm->addRow(tr("Тег:"), m_tagCombo);
    filesForm->addRow(tr("Джерело посилань:"), m_sourceEdit);
    filesForm->addRow(tr("Клас:"), m_classesEdit);
    filesForm->addRow(tr("Атрибути:"), attributesColumn);
    m_attemptsSpin->setRange(1, DownloadProfile::MaxAttempts);
    m_attemptsSpin->setValue(DownloadProfile::DefaultAttempts);
    m_attemptsSpin->setToolTip(tr("Скільки разів пробувати завантажити кожен файл (перша спроба теж рахується).\n"
                                  "Файли з помилкою пробуються знову після всього списку, у ту саму папку,\n"
                                  "після паузи, яку просить сервер (Retry-After), інакше 10 с."));
    auto *attemptsRow = new QHBoxLayout;
    attemptsRow->addWidget(m_attemptsSpin);
    attemptsRow->addStretch(1);
    filesForm->addRow(tr("Кількість спроб:"), attemptsRow);

    auto *settingsForm = new QFormLayout(settingsBox);
    settingsForm->addRow(tr("User-Agent:"), m_userAgentEdit);
    settingsForm->addRow(tr("Режим:"), modeRow);
    settingsForm->addRow(m_filesOptions);

    // --- Address and access (never saved) ---
    auto *accessBox = new QGroupBox(tr("Сторінка"), m_form);
    m_urlEdit->setPlaceholderText(QStringLiteral("https://…"));
    m_passwordEdit->setEchoMode(QLineEdit::Password);
    m_tokenEdit->setEchoMode(QLineEdit::Password);
    auto *accessForm = new QFormLayout(accessBox);
    accessForm->addRow(tr("Адреса сторінки:"), m_urlEdit);
    accessForm->addRow(tr("Ім'я користувача:"), m_userEdit);
    accessForm->addRow(tr("Пароль:"), m_passwordEdit);
    accessForm->addRow(tr("Bearer-токен:"), m_tokenEdit);
    auto *accessNote = new QLabel(tr("Ім'я, пароль і токен не зберігаються й надсилаються лише на сайт зі вказаної адреси."),
                                  accessBox);
    accessNote->setWordWrap(true);
    accessForm->addRow(accessNote);

    // --- Tags for every downloaded file (as in the metadata dialog) ---
    auto *tagsBox = new QGroupBox(tr("Теги завантажених файлів"), m_form);
    m_tagList->setSelectionMode(QAbstractItemView::ExtendedSelection);

    auto *copyAction = new QAction(tr("Копіювати теги"), m_tagList);
    copyAction->setShortcut(QKeySequence::Copy);
    copyAction->setShortcutContext(Qt::WidgetShortcut);
    connect(copyAction, &QAction::triggered, this, &DownloadDialog::copySelectedTags);
    auto *pasteAction = new QAction(tr("Вставити теги"), m_tagList);
    pasteAction->setShortcut(QKeySequence::Paste);
    pasteAction->setShortcutContext(Qt::WidgetShortcut);
    connect(pasteAction, &QAction::triggered, this, &DownloadDialog::pasteTags);
    m_tagList->addAction(copyAction);
    m_tagList->addAction(pasteAction);
    m_tagList->setContextMenuPolicy(Qt::ActionsContextMenu);
    connect(m_tagList, &QListWidget::itemSelectionChanged, this, [this] {
        m_removeTagButton->setEnabled(!m_tagList->selectedItems().isEmpty());
    });
    auto *deleteShortcut = new QShortcut(QKeySequence::Delete, m_tagList);
    deleteShortcut->setContext(Qt::WidgetShortcut);
    connect(deleteShortcut, &QShortcut::activated, this, &DownloadDialog::removeSelectedTags);
    connect(m_removeTagButton, &QPushButton::clicked, this, &DownloadDialog::removeSelectedTags);
    auto *addTagsButton = new QPushButton(tr("Додати теги"), tagsBox);
    connect(addTagsButton, &QPushButton::clicked, this, &DownloadDialog::chooseTags);
    auto *tagButtons = new QHBoxLayout;
    tagButtons->addWidget(m_removeTagButton);
    tagButtons->addWidget(addTagsButton);
    tagButtons->addStretch(1);
    auto *tagsLayout = new QVBoxLayout(tagsBox);
    tagsLayout->addWidget(m_tagList);
    tagsLayout->addLayout(tagButtons);

    // --- Where to ---
    m_folderCombo->setEditable(true);
    m_folderCombo->setInsertPolicy(QComboBox::NoInsert);
    m_folderCombo->addItems(Scanner::realSubfolders(gallery.rootFolder));
    // The folder chosen last time for this gallery; gone meanwhile: the first one, as before.
    const int remembered = m_folderCombo->findText(Db::gallerySetting(gallery.id, RootFolderKey), Qt::MatchFixedString);
    if (remembered >= 0) {
        m_folderCombo->setCurrentIndex(remembered);
    }
    // Remembered as soon as it changes: picked from the list, or a typed name once the field is left.
    const auto rememberFolder = [this] {
        const QString folder = m_folderCombo->currentText().trimmed();
        if (!folder.isEmpty() && Scanner::isValidFolderName(folder)) {
            Db::setGallerySetting(m_gallery.id, RootFolderKey, folder);
        }
    };
    connect(m_folderCombo, &QComboBox::currentIndexChanged, this, rememberFolder);
    connect(m_folderCombo->lineEdit(), &QLineEdit::editingFinished, this, rememberFolder);
    m_folderCombo->setToolTip(tr("Перша папка галереї. Файли ляжуть у нову папку в ній: «006-collection» тощо.\n"
                                 "Можна вписати нову назву — папку буде створено."));
    auto *folderForm = new QFormLayout;
    folderForm->setContentsMargins(0, 0, 0, 0);
    folderForm->addRow(tr("Коренева папка:"), m_folderCombo);

    auto *profileLayout = new QVBoxLayout(m_profileTab);
    profileLayout->addWidget(profilesBox);
    profileLayout->addWidget(settingsBox);
    profileLayout->addStretch(1);

    auto *formLayout = new QVBoxLayout(m_form);
    formLayout->setContentsMargins(0, 0, 0, 0);
    formLayout->addWidget(accessBox);
    formLayout->addWidget(tagsBox, 1); // the tag list takes the free height of the tab
    formLayout->addLayout(folderForm);

    // --- Progress + start/stop ---
    m_progress->setTextVisible(false);
    m_progress->hide();
    m_statusLabel->setTextFormat(Qt::PlainText);
    m_statusLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred); // long links don't widen the window
    m_statusLabel->hide();
    m_startButton->setText(tr("Почати завантаження"));
    connect(m_startButton, &QPushButton::clicked, this, &DownloadDialog::startOrStop);
    auto *startRow = new QHBoxLayout;
    startRow->addStretch(1);
    startRow->addWidget(m_startButton);
    startRow->addStretch(1);

    auto *statusRow = new QHBoxLayout;
    statusRow->addWidget(m_spinner, 0, Qt::AlignTop);
    statusRow->addWidget(m_statusLabel, 1);

    auto *downloadTab = new QWidget(this);
    auto *downloadLayout = new QVBoxLayout(downloadTab);
    downloadLayout->addWidget(m_form, 1);
    downloadLayout->addWidget(m_progress);
    downloadLayout->addLayout(statusRow);
    downloadLayout->addLayout(startRow);

    auto *tabs = new QTabWidget(this);
    tabs->addTab(m_profileTab, tr("Профіль"));
    tabs->addTab(downloadTab, tr("Завантаження"));
    tabs->setCurrentWidget(m_profileTab); // a profile is chosen first, then the page and the tags

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(tabs);

    // Enter in a text field must not start a download.
    for (QPushButton *button : findChildren<QPushButton *>()) {
        button->setAutoDefault(false);
    }

    m_pauseTimer.setSingleShot(true);
    connect(&m_pauseTimer, &QTimer::timeout, this, &DownloadDialog::downloadNextFile);
    m_retryTimer.setSingleShot(true);
    connect(&m_retryTimer, &QTimer::timeout, this, &DownloadDialog::startNextAttempt);
    m_countdownTimer.setInterval(250);
    connect(&m_countdownTimer, &QTimer::timeout, this, &DownloadDialog::showRetryCountdown);

    reloadProfiles(QString());
    refreshTags();
    updateModeUi();
}

DownloadDialog::~DownloadDialog()
{
    // The fetcher's reply must not write into a file that is gone.
    m_fetcher->disconnect(this);
    m_fetcher->abort();
}

void DownloadDialog::done(int result)
{
    if (m_running) {
        return; // stop first; the window can't close while it works
    }
    if (m_picker) {
        m_picker->reject();
    }
    QDialog::done(result);
}

// ---- Profiles -----------------------------------------------------------------------------

// ---- Tags ---------------------------------------------------------------------------------

// ---- Downloading --------------------------------------------------------------------------

QString DownloadDialog::shownUrl(const QUrl &url) const
{
    return m_statusLabel->fontMetrics().elidedText(url.toDisplayString(), Qt::ElideMiddle, qMax(200, m_form->width()));
}

void DownloadDialog::setRunning(bool running)
{
    m_running = running;
    m_importing = false;
    if (!running) {
        m_spinner->stop();
        m_countdownTimer.stop();
    }
    m_profileTab->setEnabled(!running);
    m_form->setEnabled(!running);
    m_progress->setVisible(running);
    m_statusLabel->setVisible(running);
    m_startButton->setEnabled(true);
    m_startButton->setText(running ? tr("Зупинити завантаження") : tr("Почати завантаження"));
    if (running && m_picker) {
        m_picker->reject(); // its tags would be lost to this run anyway
    }
}
