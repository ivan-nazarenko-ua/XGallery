#include "core/textorder.h"
#include "download/downloaddialog.h"
#include "ui/tagpickerdialog.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QListWidget>
#include <QPushButton>
#include <QtConcurrent>

#include <algorithm>

// The tags every downloaded file gets (as in the metadata dialog).

void DownloadDialog::chooseTags()
{
    if (m_picker) {
        m_picker->raise();
        m_picker->activateWindow();
        return;
    }
    // All gallery tags, plus the ones of this window the gallery doesn't have yet.
    QList<TagSection> sections = Db::shownTagSections(m_gallery.id, Db::allTags(m_gallery.id));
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

    m_picker = new TagPickerDialog(sections, m_tags, QStringList(), Db::tagCollectionCounts(m_gallery.id), this);
    m_picker->setTagGroups(Db::tagGroups(m_gallery.id), m_pendingGroups);
    m_picker->setConcealHidden(m_concealing);
    m_picker->setAttribute(Qt::WA_DeleteOnClose);
    connect(m_picker, &QDialog::accepted, this, [this] {
        for (const QString &tag : m_picker->typedWhileConcealing()) {
            if (!m_typedWhileConcealing.contains(tag)) {
                m_typedWhileConcealing << tag;
            }
        }
        for (const QString &tag : m_picker->addedTags()) {
            if (!m_tags.contains(tag)) {
                m_tags << tag;
            }
        }
        for (const QString &tag : m_picker->removedTags()) {
            m_tags.removeAll(tag);
        }
        const QStringList deleted = m_picker->deletedTags();
        for (const QString &tag : deleted) {
            m_tags.removeAll(tag);
        }
        const QHash<QString, TagPlace> groupChanges = m_picker->groupChanges();
        if (!groupChanges.isEmpty() || !deleted.isEmpty()) {
            emit galleryTagsEdited(groupChanges, deleted);
        }
        keepPendingGroups(groupChanges);
        applyConcealment(); // tags just made hidden leave the list while concealing
        refreshTags();
    });
    m_picker->show();
}

void DownloadDialog::removeSelectedTags()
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
    refreshTags();
    // The tag now in the place of the (first) removed one is selected, the last one if the end was removed:
    // one click after another removes a run of tags (owner's rule, as in the metadata dialog).
    if (m_tagList->count() > 0) {
        m_tagList->setCurrentRow(qMin(firstRow, m_tagList->count() - 1));
        m_tagList->scrollToItem(m_tagList->currentItem());
    }
}

void DownloadDialog::copySelectedTags()
{
    QStringList selected;
    const auto items = m_tagList->selectedItems();
    for (const QListWidgetItem *item : items) {
        selected << item->text();
    }
    if (selected.isEmpty()) {
        return;
    }
    std::sort(selected.begin(), selected.end(), lessCaseInsensitive);
    QGuiApplication::clipboard()->setText(selected.join(", "));
}

void DownloadDialog::pasteTags()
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
    refreshTags();
}

void DownloadDialog::setConcealedTags(bool concealing, const QStringList &hiddenTags)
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
        m_concealedTags.clear();
    }
    if (m_picker) {
        m_picker->setConcealHidden(concealing);
        if (!concealing) { // opened without the hidden tags
            m_picker->addMissingTags(Db::shownTagSections(m_gallery.id, Db::allTags(m_gallery.id)));
        }
    }
    refreshTags();
}

void DownloadDialog::applyConcealment()
{
    if (!m_concealing) {
        return;
    }
    QStringList hidden = m_hiddenTags;
    for (auto it = m_pendingGroups.cbegin(); it != m_pendingGroups.cend(); ++it) {
        if (it.value().hidden) {
            hidden << it.key();
        }
    }
    for (qsizetype i = m_tags.size() - 1; i >= 0; --i) {
        const QString tag = m_tags.at(i);
        if (!hidden.contains(tag) || m_typedWhileConcealing.contains(tag)) {
            continue;
        }
        m_tags.removeAt(i);
        if (!m_concealedTags.contains(tag)) {
            m_concealedTags << tag;
        }
    }
}

void DownloadDialog::keepPendingGroups(const QHash<QString, TagPlace> &changes)
{
    // Only tags of this window the gallery doesn't know: the stored ones got their group already.
    const QStringList stored = Db::allTags(m_gallery.id);
    // Concealed tags were not in the picker: they keep theirs.
    QHash<QString, TagPlace> kept;
    for (auto it = m_pendingGroups.cbegin(); it != m_pendingGroups.cend(); ++it) {
        if (m_concealedTags.contains(it.key())) {
            kept.insert(it.key(), it.value());
        }
    }
    m_pendingGroups = kept;
    for (auto it = changes.cbegin(); it != changes.cend(); ++it) {
        if (m_tags.contains(it.key()) && !stored.contains(it.key())) {
            m_pendingGroups.insert(it.key(), it.value());
        }
    }
}

void DownloadDialog::refreshTags()
{
    std::sort(m_tags.begin(), m_tags.end(), lessCaseInsensitive);
    m_tagList->clear();
    m_tagList->addItems(m_tags);
    m_removeTagButton->setEnabled(false);
    if (m_picker) {
        m_picker->setAssignedTags(m_tags);
    }
}
