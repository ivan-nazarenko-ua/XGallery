#include "ui/imagemetadialog.h"

#include "core/mediafiles.h"
#include "core/textorder.h"
#include "db/database.h"
#include "ui/imageviewer.h"
#include "ui/tagpickerdialog.h"

#include <QAction>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPushButton>
#include <QShortcut>
#include <QStandardPaths>
#include <QUrl>
#include <QVBoxLayout>

namespace {

constexpr int PreviewSize = 220;
const char ExportFolderKey[] = "last_export_folder";

} // namespace

ImageMetaDialog::ImageMetaDialog(const QStringList &filePaths, const QStringList &imageTags,
                                 const QList<TagSection> &galleryTags, QWidget *parent)
    : QDialog(parent)
    , m_galleryTags(galleryTags)
    , m_tags(imageTags)
    , m_initialTags(imageTags)
    , m_tagList(new QListWidget(this))
    , m_removeButton(new QPushButton(tr("Видалити тег"), this))
    , m_nameEdit(new QLineEdit(QFileInfo(filePaths.value(0)).fileName(), this))
{
    const bool bulk = filePaths.size() > 1;
    const QString filePath = filePaths.value(0);
    setWindowTitle(bulk ? tr("Групове редагування тегів — файлів: %1").arg(filePaths.size())
                        : tr("Метаінформація — %1").arg(QFileInfo(filePath).fileName()));
    setMinimumWidth(560);

    // Preview + path (single file) or the list of chosen files (bulk)
    m_filePaths = filePaths;
    auto *preview = new QLabel(this);
    m_preview = preview;
    preview->setFixedSize(PreviewSize, PreviewSize);
    preview->setAlignment(Qt::AlignCenter);
    QWidget *pathLabel = nullptr;
    if (bulk) {
        preview->setText(tr("Обрано файлів: %1").arg(filePaths.size()));
        preview->setFixedHeight(40);
        // May be dozens of files (the selection spans pages): a scrollable list.
        auto *files = new QListWidget(this);
        for (const QString &path : filePaths) {
            auto *item = new QListWidgetItem(QFileInfo(path).fileName(), files);
            item->setToolTip(QDir::toNativeSeparators(path));
        }
        files->setSelectionMode(QAbstractItemView::NoSelection);
        files->setFixedWidth(PreviewSize);
        files->setToolTip(tr("Клік — відкрити файл"));
        connect(files, &QListWidget::itemClicked, this,
                [this, files](QListWidgetItem *item) { openFile(files->row(item)); });
        pathLabel = files;
    } else {
        updatePreview();
        if (MediaFiles::kindOf(filePath) != MediaFiles::Kind::Other) {
            preview->setCursor(Qt::PointingHandCursor);
            preview->setToolTip(tr("Клік — відкрити"));
            preview->installEventFilter(this);
        }
        auto *label = new QLabel(QDir::toNativeSeparators(filePath), this);
        label->setWordWrap(true);
        label->setTextInteractionFlags(Qt::TextSelectableByMouse);
        pathLabel = label;
    }

    // Tags
    m_tagList->setSelectionMode(QAbstractItemView::ExtendedSelection);
    // Ctrl+C belongs to the list only (the path label has its own); Ctrl+V works in the whole
    // dialog, text fields keep theirs. Copy stays enabled with nothing selected: a disabled action
    // would hand Ctrl+C to QListWidget, which puts the current row into the clipboard.
    auto *copyAction = new QAction(tr("Копіювати теги"), m_tagList);
    copyAction->setShortcut(QKeySequence::Copy);
    copyAction->setShortcutContext(Qt::WidgetShortcut);
    connect(copyAction, &QAction::triggered, this, &ImageMetaDialog::copySelectedTags);
    auto *pasteAction = new QAction(tr("Вставити теги"), m_tagList);
    pasteAction->setShortcut(QKeySequence::Paste);
    connect(pasteAction, &QAction::triggered, this, &ImageMetaDialog::pasteTags);
    m_tagList->addAction(copyAction);
    m_tagList->addAction(pasteAction);
    m_tagList->setContextMenuPolicy(Qt::ActionsContextMenu);
    connect(m_tagList, &QListWidget::itemSelectionChanged, this, [this] {
        m_removeButton->setEnabled(!m_tagList->selectedItems().isEmpty());
    });
    connect(m_removeButton, &QPushButton::clicked, this, &ImageMetaDialog::removeSelectedTags);
    m_tagList->setToolTip(tr("Подвійний клік — додати тег у поле «Містить» головного вікна"));
    connect(m_tagList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) {
        emit tagActivated(item->text());
    });
    auto *deleteShortcut = new QShortcut(QKeySequence::Delete, m_tagList);
    connect(deleteShortcut, &QShortcut::activated, this, &ImageMetaDialog::removeSelectedTags);

    auto *addTagsButton = new QPushButton(tr("Додати теги"), this);
    connect(addTagsButton, &QPushButton::clicked, this, &ImageMetaDialog::chooseTags);
    auto *tagButtons = new QHBoxLayout;
    tagButtons->addWidget(m_removeButton);
    tagButtons->addWidget(addTagsButton);
    tagButtons->addStretch(1);

    auto *form = new QFormLayout;
    if (!bulk) {
        form->addRow(tr("Ім'я файлу:"), m_nameEdit);
    } else {
        m_nameEdit->hide();
    }

    auto *tagsColumn = new QVBoxLayout;
    tagsColumn->addWidget(new QLabel(bulk ? tr("Спільні теги обраних файлів:") : tr("Теги зображення:"), this));
    tagsColumn->addWidget(m_tagList, 1);
    tagsColumn->addLayout(tagButtons);
    tagsColumn->addLayout(form);

    auto *previewColumn = new QVBoxLayout;
    previewColumn->addWidget(preview);
    if (!bulk && MediaFiles::kindOf(filePath) == MediaFiles::Kind::Image) {
        m_coverButton = new QPushButton(tr("Встановити обкладинкою"), this);
        m_coverButton->setToolTip(tr("Зробити це зображення обкладинкою його колекції (після «Зберегти»)"));
        connect(m_coverButton, &QPushButton::clicked, this, [this] {
            m_coverRequested = true;
            m_coverButton->setEnabled(false);
        });
        previewColumn->addWidget(m_coverButton);
    }
    previewColumn->addWidget(pathLabel);
    previewColumn->addStretch();

    auto *top = new QHBoxLayout;
    top->addLayout(previewColumn);
    top->addLayout(tagsColumn, 1);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Save)->setText(tr("Зберегти"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("Скасувати"));
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    QPushButton *deleteButton = buttons->addButton(tr("Видалити файл…"), QDialogButtonBox::DestructiveRole);
    deleteButton->setVisible(!bulk);
    connect(deleteButton, &QPushButton::clicked, this, [this, filePath] {
        QMessageBox box(QMessageBox::Warning, tr("Видалити файл"),
                        tr("Перемістити файл у Кошик і прибрати його з галереї?\n\n%1")
                            .arg(QDir::toNativeSeparators(filePath)),
                        QMessageBox::NoButton, this);
        QPushButton *yes = box.addButton(tr("Видалити"), QMessageBox::DestructiveRole);
        QPushButton *no = box.addButton(tr("Скасувати"), QMessageBox::RejectRole);
        box.setDefaultButton(no);
        box.exec();
        if (box.clickedButton() == yes) {
            done(DeleteRequested); // the caller does the actual deletion
        }
    });
    QPushButton *exportButton = buttons->addButton(tr("Експорт…"), QDialogButtonBox::ActionRole);
    exportButton->setVisible(!bulk);
    connect(exportButton, &QPushButton::clicked, this, &ImageMetaDialog::chooseExportDestination);

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(top, 1);
    layout->addWidget(buttons);

    // Enter in the file name field must not press some button of the dialog.
    for (QPushButton *button : findChildren<QPushButton *>()) {
        button->setAutoDefault(false);
    }

    std::sort(m_tags.begin(), m_tags.end(), lessCaseInsensitive);
    refresh();
}

void ImageMetaDialog::setAllowUpscale(bool allow)
{
    m_allowUpscale = allow;
}

void ImageMetaDialog::setKeepExtension(bool keep)
{
    m_keepExtension = keep;
    const QFileInfo original(m_filePaths.value(0));
    m_nameEdit->setText(keep ? original.completeBaseName() : original.fileName());
}

void ImageMetaDialog::setIsCover(bool isCover)
{
    if (!m_coverButton) {
        return;
    }
    m_coverButton->setEnabled(!isCover && !m_coverRequested);
    if (isCover) {
        m_coverButton->setToolTip(tr("Це зображення вже є обкладинкою своєї колекції"));
    }
}

void ImageMetaDialog::setExporting(bool exporting)
{
    m_exporting = exporting;
    setEnabled(!exporting);
}

void ImageMetaDialog::chooseExportDestination()
{
    const QFileInfo source(m_filePaths.value(0));
    const QString folder = Db::setting(ExportFolderKey,
                                       QStandardPaths::writableLocation(QStandardPaths::PicturesLocation));
    const QString suffix = source.suffix();
    const QString destination = QFileDialog::getSaveFileName(
        this, tr("Експорт файлу"), QDir(folder).filePath(source.fileName()),
        tr("Файли %1 (*.%2)").arg(suffix.toUpper(), suffix.toLower())); // also adds a forgotten extension
    if (destination.isEmpty()) {
        return;
    }
    Db::setSetting(ExportFolderKey, QFileInfo(destination).absolutePath());
    emit exportRequested(destination);
}

void ImageMetaDialog::updatePreview()
{
    const QImage image = MediaFiles::makeThumbnail(m_filePaths.value(0), PreviewSize); // also handles videos
    if (image.isNull()) {
        m_preview->setText(tr("(не читається)"));
    } else {
        m_preview->setPixmap(QPixmap::fromImage(image));
    }
}

bool ImageMetaDialog::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_preview && event->type() == QEvent::MouseButtonRelease
        && static_cast<QMouseEvent *>(event)->button() == Qt::LeftButton) {
        openFile(0);
        return true;
    }
    return QDialog::eventFilter(watched, event);
}

// Image: viewer walking through the images of this dialog (just one in single mode).
// Video: the program Windows associates with it. Anything else: nothing.
void ImageMetaDialog::openFile(int index)
{
    const QString path = m_filePaths.value(index);
    switch (MediaFiles::kindOf(path)) {
    case MediaFiles::Kind::Image: {
        QStringList images;
        int current = 0;
        for (int i = 0; i < m_filePaths.size(); ++i) {
            if (MediaFiles::kindOf(m_filePaths[i]) != MediaFiles::Kind::Image) {
                continue;
            }
            if (i == index) {
                current = int(images.size());
            }
            images << m_filePaths[i];
        }
        // A child of the dialog, so it works while the dialog is modal and closes with it.
        auto *viewer = new ImageViewer(images, current, m_allowUpscale, this);
        // This dialog edits the very files the viewer shows: deleting one under it is not allowed.
        viewer->setDeleteRefusal(m_filePaths.size() == 1
            ? tr("Тут файл не видалити: його зараз редагує вікно метаданих.\n"
                 "Закрийте переглядач і натисніть «Видалити файл…» у вікні метаданих.")
            : tr("Тут файл не видалити: зараз відкрите групове редагування тегів цих файлів.\n"
                 "Закрийте вікно метаданих і видаліть файл з переглядача колекції."));
        connect(viewer, &ImageViewer::fileChanged, this, [this](const QString &file) {
            if (m_filePaths.size() == 1) {
                updatePreview(); // a saved rotation shows up here too
            }
            emit fileChanged(file);
        });
        viewer->show();
        break;
    }
    case MediaFiles::Kind::Video:
        if (!QDesktopServices::openUrl(QUrl::fromLocalFile(path))) {
            QMessageBox::warning(this, windowTitle(),
                                 tr("Не вдалося відкрити файл:\n%1").arg(QDir::toNativeSeparators(path)));
        }
        break;
    case MediaFiles::Kind::Other:
        break;
    }
}

void ImageMetaDialog::done(int result)
{
    if (m_exporting) {
        return;
    }
    // Open viewers may hold an unsaved rotation: let them ask first; "Cancel" keeps the dialog open.
    for (ImageViewer *viewer : findChildren<ImageViewer *>(Qt::FindDirectChildrenOnly)) {
        if (!viewer->close()) {
            return;
        }
    }
    if (m_picker) {
        m_picker->reject(); // what it wasn't told to save is dropped, as with its cancel button
    }
    QDialog::done(result);
}

QString ImageMetaDialog::fileName() const
{
    const QString text = m_nameEdit->text();
    if (!m_keepExtension) {
        return text;
    }
    const QFileInfo original(m_filePaths.value(0));
    if (text == original.completeBaseName()) {
        return original.fileName();
    }
    // A cleared field stays empty, otherwise it would turn into the valid name ".jpg".
    const QString base = text.trimmed();
    return base.isEmpty() ? QString() : base + '.' + original.suffix();
}
