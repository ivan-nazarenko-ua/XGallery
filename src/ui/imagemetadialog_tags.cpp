#include "core/textorder.h"
#include "db/database.h"
#include "ui/imagemetadialog.h"
#include "ui/tagpickerdialog.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QListWidget>
#include <QPushButton>

// The file's tags: the list, the tag picker, the clipboard, hidden tags.

QStringList ImageMetaDialog::tags() const
{
    QStringList all = m_tags;
    for (const QString &tag : m_concealedTags) {
        if (!all.contains(tag)) {
            all << tag;
        }
    }
    std::sort(all.begin(), all.end(), lessCaseInsensitive);
    return all;
}

QStringList ImageMetaDialog::addedTags() const
{
    QStringList added;
    for (const QString &tag : tags()) {
        if (!m_initialTags.contains(tag)) {
            added << tag;
        }
    }
    return added;
}

QStringList ImageMetaDialog::removedTags() const
{
    const QStringList all = tags();
    QStringList removed;
    for (const QString &tag : m_initialTags) {
        if (!all.contains(tag)) {
            removed << tag;
        }
    }
    return removed;
}

void ImageMetaDialog::setConcealedTags(bool concealing, const QStringList &hiddenTags)
{
    m_hiddenTags = hiddenTags;
    m_concealing = concealing;
    if (concealing) {
        applyConcealment();
    } else {
        for (const QString &tag : std::as_const(m_concealedTags)) {
            if (!m_tags.contains(tag)) {
                m_tags << tag;
            }
        }
        for (const QString &tag : std::as_const(m_concealedPartial)) {
            if (!m_partialTags.contains(tag)) {
                m_partialTags << tag;
            }
        }
        m_concealedTags.clear();
        m_concealedPartial.clear();
        std::sort(m_tags.begin(), m_tags.end(), lessCaseInsensitive);
    }
    if (m_picker) {
        m_picker->setConcealHidden(concealing);
        if (!concealing) {
            m_picker->addMissingTags(m_galleryTags); // opened without the hidden tags (setGalleryTags came first)
        }
    }
    refresh();
}

void ImageMetaDialog::applyConcealment()
{
    if (!m_concealing) {
        return;
    }
    QStringList hidden = m_hiddenTags;
    for (auto it = m_groupChanges.cbegin(); it != m_groupChanges.cend(); ++it) {
        if (it.value().hidden) {
            hidden << it.key(); // new tags made hidden here: not stored yet
        }
    }
    const auto conceal = [&](QStringList &shown, QStringList &concealed) {
        for (qsizetype i = shown.size() - 1; i >= 0; --i) {
            const QString tag = shown.at(i);
            if (!hidden.contains(tag) || m_typedWhileConcealing.contains(tag)) {
                continue;
            }
            shown.removeAt(i);
            if (!concealed.contains(tag)) {
                concealed << tag;
            }
        }
    };
    conceal(m_tags, m_concealedTags);
    conceal(m_partialTags, m_concealedPartial);
}

void ImageMetaDialog::chooseTags()
{
    if (m_picker) {
        m_picker->raise();
        m_picker->activateWindow();
        return;
    }

    // All gallery tags, plus the file's tags the DB doesn't know yet (typed, pasted).
    // (The partial ones of a bulk edit are stored tags anyway.)
    QList<TagSection> sections = m_galleryTags;
    QStringList known;
    for (const TagSection &section : std::as_const(sections)) {
        known << section.tags;
    }
    QStringList extra;
    for (const QString &tag : std::as_const(m_tags)) {
        if (!known.contains(tag)) {
            extra << tag;
        }
    }
    if (!extra.isEmpty()) {
        if (sections.isEmpty() || sections.first().groupId != 0 || sections.first().hidden) {
            sections.prepend(TagSection{});
        }
        sections.first().tags << extra;
        std::sort(sections.first().tags.begin(), sections.first().tags.end(), lessCaseInsensitive);
    }

    // A child of the dialog, so it works while the dialog is modal.
    m_picker = new TagPickerDialog(sections, m_tags, m_partialTags, m_tagCollectionCounts, this);
    m_picker->setTagGroups(m_tagGroups, m_groupChanges); // the sections are the stored groups
    m_picker->setConcealHidden(m_concealing);
    m_picker->setAttribute(Qt::WA_DeleteOnClose);
    connect(m_picker, &QDialog::accepted, this, [this] {
        for (const QString &tag : m_picker->typedWhileConcealing()) {
            if (!m_typedWhileConcealing.contains(tag)) {
                m_typedWhileConcealing << tag;
            }
        }
        const QStringList added = m_picker->addedTags();
        for (const QString &tag : added) {
            if (!m_tags.contains(tag)) {
                m_tags << tag;
            }
        }
        const QStringList removed = m_picker->removedTags();
        for (const QString &tag : removed) {
            m_tags.removeAll(tag);
        }
        // A tag deleted from the gallery is gone from these files already: given again, it is a new tag.
        const QStringList deleted = m_picker->deletedTags();
        for (const QString &tag : deleted) {
            m_tags.removeAll(tag);
            if (m_concealedTags.contains(tag) || m_concealedPartial.contains(tag)) {
                continue; // a concealed hidden tag stays the files' (the deletion of a hidden tag typed in is not saved)
            }
            m_initialTags.removeAll(tag);
            m_partialTags.removeAll(tag);
        }
        // Written at once, like the download window does it: the caller refreshes m_galleryTags meanwhile.
        const QHash<QString, TagPlace> groupChanges = m_picker->groupChanges();
        if (!groupChanges.isEmpty() || !deleted.isEmpty()) {
            emit galleryTagsEdited(groupChanges, deleted);
        }
        // Tags the gallery doesn't have yet keep their group until the file's tags are saved.
        QStringList stored;
        for (const TagSection &section : std::as_const(m_galleryTags)) {
            stored << section.tags;
        }
        // (Concealed ones were not in that picker: they keep theirs.)
        QHash<QString, TagPlace> kept;
        for (auto it = m_groupChanges.cbegin(); it != m_groupChanges.cend(); ++it) {
            if (m_concealedTags.contains(it.key())) {
                kept.insert(it.key(), it.value());
            }
        }
        m_groupChanges = kept;
        for (auto it = groupChanges.cbegin(); it != groupChanges.cend(); ++it) {
            if (m_tags.contains(it.key()) && !stored.contains(it.key())) {
                m_groupChanges.insert(it.key(), it.value());
            }
        }
        std::sort(m_tags.begin(), m_tags.end(), lessCaseInsensitive);
        applyConcealment(); // tags just made hidden leave the list while concealing
        refresh();
    });
    m_picker->show();
}

void ImageMetaDialog::removeSelectedTags()
{
    const auto selected = m_tagList->selectedItems();
    if (selected.isEmpty()) {
        return;
    }
    int firstRow = m_tagList->count();
    for (const QListWidgetItem *item : selected) {
        firstRow = qMin(firstRow, m_tagList->row(item));
        m_tags.removeAll(item->text());
    }
    refresh();
    // The tag that took the place of the (first) removed one is selected, the last one if the end was removed:
    // one click after another removes a run of tags (owner's rule).
    if (m_tagList->count() > 0) {
        m_tagList->setCurrentRow(qMin(firstRow, m_tagList->count() - 1)); // selects it; the button follows
        m_tagList->scrollToItem(m_tagList->currentItem());
    }
}

void ImageMetaDialog::copySelectedTags()
{
    QStringList selected;
    const auto items = m_tagList->selectedItems();
    for (const QListWidgetItem *item : items) {
        selected << item->text();
    }
    if (selected.isEmpty()) {
        return;
    }
    std::sort(selected.begin(), selected.end(), lessCaseInsensitive); // items come in click order
    QGuiApplication::clipboard()->setText(selected.join(", "));
}

void ImageMetaDialog::pasteTags()
{
    const QStringList pasted = Db::tagsFromText(QGuiApplication::clipboard()->text());
    for (const QString &tag : pasted) {
        if (!m_tags.contains(tag)) {
            m_tags << tag;
        }
        if (m_concealing && !m_typedWhileConcealing.contains(tag)) {
            m_typedWhileConcealing << tag;
        }
    }
    std::sort(m_tags.begin(), m_tags.end(), lessCaseInsensitive);
    refresh();
}

void ImageMetaDialog::refresh()
{
    m_tagList->clear();
    m_tagList->addItems(m_tags);
    m_removeButton->setEnabled(false);

    if (m_picker) {
        m_picker->setAssignedTags(m_tags); // the file's tags can change while the picker is open
    }
}
