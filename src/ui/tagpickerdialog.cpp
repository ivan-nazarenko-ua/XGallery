#include "ui/tagpickerdialog.h"

#include "db/database.h"
#include "ui/widgets/wrappedtext.h"
#include "ui/widgets/wrappingcheckbox.h"
#include "ui/widgets/wrappinglabel.h"

#include <QCheckBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QTextLayout>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace {

constexpr int MinColumnWidth = 150; // as many columns as fit, each at least this wide

} // namespace

TagPickerDialog::TagPickerDialog(const QList<TagSection> &sections, const QStringList &assignedTags,
                                 const QStringList &partialTags, const QHash<QString, int> &collectionCounts,
                                 QWidget *parent)
    : QDialog(parent)
    , m_assignedTags(assignedTags)
    , m_partialTags(partialTags)
    , m_collectionCounts(collectionCounts)
    , m_newTagsEdit(new QLineEdit(this))
    , m_scrollArea(new QScrollArea(this))
    , m_grid(new QGridLayout)
{
    setWindowTitle(tr("Додати теги"));
    resize(800, 600); // as the main window starts

    auto *newRow = new QHBoxLayout;
    newRow->addWidget(new QLabel(tr("Нові теги:"), this));
    m_newTagsEdit->setPlaceholderText(tr("теги через кому"));
    newRow->addWidget(m_newTagsEdit, 1);
    auto *addButton = new QPushButton(tr("Додати"), this);
    newRow->addWidget(addButton);
    connect(addButton, &QPushButton::clicked, this, &TagPickerDialog::addTagsFromField);
    connect(m_newTagsEdit, &QLineEdit::returnPressed, this, &TagPickerDialog::addTagsFromField);

    auto *content = new QWidget(m_scrollArea);
    auto *contentLayout = new QVBoxLayout(content);
    contentLayout->addLayout(m_grid);
    contentLayout->addStretch(1); // few tags stay at the top instead of spreading over the height

    m_scrollArea->setWidget(content);
    m_scrollArea->setWidgetResizable(true);
    m_scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_scrollArea->installEventFilter(this); // its width sets the number of columns

    for (const TagSection &section : sections) {
        if (section.groupId != 0 && !m_groupOrder.contains(section.groupId)) { // hidden tags: a group comes twice
            m_groupOrder << section.groupId;
            m_groupNames.insert(section.groupId, section.groupName);
        }
        for (const QString &tag : section.tags) {
            Entry entry = makeEntry(tag, true);
            entry.place = entry.originalPlace = TagPlace{section.groupId, section.hidden};
            syncEntry(entry);
            m_entries << entry;
        }
    }
    layoutEntries();

    auto *saveButton = new QPushButton(tr("Зберегти"), this);
    auto *cancelButton = new QPushButton(tr("Відмінити"), this);
    connect(saveButton, &QPushButton::clicked, this, &TagPickerDialog::accept);
    connect(cancelButton, &QPushButton::clicked, this, &TagPickerDialog::reject);
    auto *buttons = new QHBoxLayout;
    buttons->addStretch(1);
    buttons->addWidget(saveButton);
    buttons->addWidget(cancelButton);
    buttons->addStretch(1);

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(newRow);
    layout->addWidget(m_scrollArea, 1);
    layout->addLayout(buttons);

    // Enter in the "new tags" field must add the tags, not press some button of the dialog.
    for (QPushButton *button : findChildren<QPushButton *>()) {
        button->setAutoDefault(false);
    }
}

void TagPickerDialog::setAssignedTags(const QStringList &tags)
{
    m_assignedTags = tags;
    QStringList shown;
    for (Entry &entry : m_entries) {
        shown << entry.tag;
        if (!isTouched(entry)) {
            syncEntry(entry);
        }
    }

    // Tags the file got meanwhile (pasted) that this window doesn't show yet.
    QList<Entry> fresh;
    for (const QString &tag : tags) {
        if (shown.contains(tag)) {
            continue;
        }
        const bool wasDeleted = m_deletedTags.removeAll(tag) > 0; // given again: not deleted after all
        Entry entry = makeEntry(tag, wasDeleted);
        syncEntry(entry);
        fresh << entry;
    }
    if (!fresh.isEmpty()) {
        m_entries = fresh + m_entries;
        layoutEntries();
    }
}

bool TagPickerDialog::isTouched(const Entry &entry)
{
    return entry.box->isEnabled() && entry.box->isChecked() != entry.initiallyChecked;
}

void TagPickerDialog::syncEntry(Entry &entry)
{
    const bool assigned = m_assignedTags.contains(entry.tag);
    const bool partial = !assigned && m_partialTags.contains(entry.tag);
    entry.initiallyChecked = assigned;
    entry.box->setTristate(partial);
    entry.box->setCheckState(partial ? Qt::PartiallyChecked : assigned ? Qt::Checked : Qt::Unchecked);
    entry.box->setEnabled(!partial);
    entry.box->setToolTip(partial ? tr("%1\nЦей тег є лише в частини обраних файлів, тут його не змінити.\n"
                                       "Щоб дати його всім файлам, впиши його в «Нові теги».").arg(entry.tag)
                                  : entry.tag);
}

QStringList TagPickerDialog::addedTags() const
{
    QStringList added;
    for (const Entry &entry : m_entries) {
        if (isTouched(entry) && entry.box->isChecked()) {
            added << entry.tag;
        }
    }
    return added;
}

QStringList TagPickerDialog::removedTags() const
{
    QStringList removed;
    for (const Entry &entry : m_entries) {
        if (isTouched(entry) && !entry.box->isChecked()) {
            removed << entry.tag;
        }
    }
    return removed;
}

QStringList TagPickerDialog::deletedTags() const
{
    return m_deletedTags;
}

void TagPickerDialog::addMissingTags(const QList<TagSection> &sections)
{
    bool added = false;
    for (const TagSection &section : sections) {
        for (const QString &tag : section.tags) {
            const bool shown = std::any_of(m_entries.cbegin(), m_entries.cend(),
                                           [&tag](const Entry &entry) { return entry.tag == tag; });
            if (shown || m_deletedTags.contains(tag)) {
                continue;
            }
            Entry entry = makeEntry(tag, true);
            entry.place = entry.originalPlace = TagPlace{section.groupId, section.hidden};
            syncEntry(entry);
            insertEntry(entry);
            added = true;
        }
    }
    if (added) {
        layoutEntries();
    }
}

void TagPickerDialog::setConcealHidden(bool conceal)
{
    if (conceal == m_concealHidden) {
        return;
    }
    m_concealHidden = conceal;
    layoutEntries();
}

QHash<QString, TagPlace> TagPickerDialog::groupChanges() const
{
    QHash<QString, TagPlace> changes;
    for (const Entry &entry : m_entries) {
        if (entry.place != entry.originalPlace) {
            changes.insert(entry.tag, entry.place);
        }
    }
    return changes;
}

void TagPickerDialog::setTagGroups(const QList<TagGroup> &groups, const QHash<QString, TagPlace> &pending)
{
    m_groupsEditable = true;
    m_groupOrder.clear();
    for (const TagGroup &group : groups) {
        m_groupOrder << group.id;
        m_groupNames.insert(group.id, group.name);
    }
    bool moved = false;
    for (auto it = pending.cbegin(); it != pending.cend(); ++it) {
        const qsizetype index = std::distance(m_entries.cbegin(),
                                              std::find_if(m_entries.cbegin(), m_entries.cend(),
                                                           [&it](const Entry &entry) { return entry.tag == it.key(); }));
        if (index == m_entries.size() || (it.value().groupId != 0 && !m_groupOrder.contains(it.value().groupId))) {
            continue; // the tag isn't shown, or its group is gone
        }
        Entry entry = m_entries.takeAt(index);
        entry.place = it.value();
        insertEntry(entry);
        moved = true;
    }
    if (moved) {
        layoutEntries();
    }
}

void TagPickerDialog::accept()
{
    // Tags typed but not yet added with the button count as well.
    if (addTagsFromField()) {
        QDialog::accept();
    }
}

TagPickerDialog::Entry TagPickerDialog::makeEntry(const QString &tag, bool inDatabase)
{
    // Equal columns: a long name wraps onto more lines instead of widening its column.
    auto *box = new WrappingCheckBox(QStringLiteral("%1 (%2)").arg(tag).arg(m_collectionCounts.value(tag)),
                                     m_scrollArea->widget());
    box->setToolTip(tag);
    box->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(box, &QWidget::customContextMenuRequested, this, [this, box](const QPoint &pos) { showTagMenu(box, pos); });
    Entry entry;
    entry.tag = tag;
    entry.box = box;
    entry.inDatabase = inDatabase;
    return entry;
}

QWidget *TagPickerDialog::groupLabel(qint64 groupId)
{
    QWidget *&label = m_groupLabels[groupId];
    if (!label) {
        const QString name = m_groupNames.value(groupId);
        label = new WrappingLabel(name, m_scrollArea->widget());
        QFont font = label->font();
        font.setBold(true);
        label->setFont(font);
        label->setToolTip(tr("Група тегів «%1»").arg(name));
    }
    return label;
}

bool TagPickerDialog::addTagsFromField()
{
    QStringList tags;
    const QStringList parts = m_newTagsEdit->text().split(',', Qt::SkipEmptyParts);
    for (const QString &part : parts) {
        const QString tag = Db::normalizeTag(part);
        if (tag.isEmpty() || tags.contains(tag)) {
            continue;
        }
        if (!Db::isValidTagName(tag)) {
            QMessageBox::warning(this, windowTitle(), tr("Назва тегу не може містити символи «,», «<», «>», «/» і «\\»."));
            return false;
        }
        tags << tag;
    }
    m_newTagsEdit->clear();
    if (m_concealHidden) {
        m_typedWhileConcealing << tags;
    }

    QList<Entry> fresh;
    QCheckBox *lastExisting = nullptr;
    bool moved = false;
    for (const QString &tag : std::as_const(tags)) {
        auto found = std::find_if(m_entries.begin(), m_entries.end(),
                                  [&tag](const Entry &entry) { return entry.tag == tag; });
        if (found != m_entries.end() && isConcealed(*found)) {
            // A concealed hidden tag typed in: shown like any ordinary tag without a group, as if it were new.
            // (Its place change is not saved: the caller ignores hidden tags typed while concealing.)
            Entry entry = *found;
            m_entries.erase(found);
            entry.place = {};
            insertEntry(entry);
            moved = true;
            found = std::find_if(m_entries.begin(), m_entries.end(),
                                 [&tag](const Entry &other) { return other.tag == tag; });
        }
        if (found != m_entries.end()) {
            // A locked partial tag typed here goes to all the files.
            found->box->setTristate(false);
            found->box->setEnabled(true);
            found->box->setToolTip(tag);
            found->box->setChecked(true);
            lastExisting = found->box;
        } else {
            // Typing a tag marked for deletion takes the deletion back.
            const bool wasDeleted = m_deletedTags.removeAll(tag) > 0;
            Entry entry = makeEntry(tag, wasDeleted);
            entry.initiallyChecked = m_assignedTags.contains(tag);
            entry.box->setChecked(true);
            fresh << entry;
        }
    }

    if (!fresh.isEmpty()) {
        // First in the table: in alphabetical order they could land far below the visible part.
        m_entries = fresh + m_entries;
        layoutEntries();
        m_scrollArea->verticalScrollBar()->setValue(0);
    } else if (lastExisting) {
        if (moved) {
            layoutEntries();
        }
        QTimer::singleShot(0, this, [this, target = QPointer<QCheckBox>(lastExisting)] {
            if (target) {
                m_scrollArea->ensureWidgetVisible(target);
            }
        });
    }
    return true;
}

bool TagPickerDialog::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_scrollArea && event->type() == QEvent::Resize) {
        // Counted as if the vertical scroll bar were always there: its coming and going can't flip the count.
        const int width = m_scrollArea->contentsRect().width()
                          - m_scrollArea->verticalScrollBar()->sizeHint().width();
        const int columns = qMax(1, width / MinColumnWidth);
        if (columns != m_columns) {
            m_columns = columns;
            layoutEntries();
        }
    }
    return QDialog::eventFilter(watched, event);
}
