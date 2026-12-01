#include "core/mediafiles.h"
#include "download/downloaddialog.h"
#include "scan/scanner.h"
#include "ui/collectiondialog.h"
#include "ui/gallerydialog.h"
#include "ui/imagemetadialog.h"
#include "ui/mainwindow/mainwindow.h"
#include "ui/widgets/wrappedtext.h"

#include <QFileInfo>
#include <QLineEdit>
#include <QMessageBox>
#include <QStatusBar>
#include <QtConcurrent>

#include <algorithm>

// Editing the tags of files: one file, several, gallery-wide edits from tag pickers.

// Connects what a metadata dialog needs from the main window.
void MainWindow::wireMetaDialog(ImageMetaDialog &dialog)
{
    const Gallery *gallery = currentGallery();
    dialog.setAllowUpscale(gallery->allowUpscale);
    dialog.setKeepExtension(m_keepExtensionAction->isChecked());
    dialog.setTagCollectionCounts(Db::tagCollectionCounts(gallery->id));
    dialog.setTagGroups(Db::tagGroups(gallery->id));
    beginTagDialogSession();
    m_metaDialog = &dialog;
    if (hidesHiddenTags()) {
        dialog.setConcealedTags(true, Db::hiddenTags(gallery->id));
    }
    connect(&dialog, &ImageMetaDialog::galleryTagsEdited, this,
            [this, &dialog, galleryId = gallery->id](const QHash<QString, TagPlace> &groupChanges,
                                                     const QStringList &deleted) {
                applyGalleryTagEdits(galleryId, groupChanges, deleted);
                // The next tag picker of this dialog shows the gallery as it is now.
                dialog.setGalleryTags(Db::shownTagSections(galleryId, Db::allTags(galleryId)));
                dialog.setConcealedTags(hidesHiddenTags(), Db::hiddenTags(galleryId));
                dialog.setTagCollectionCounts(Db::tagCollectionCounts(galleryId));
            });
    connect(&dialog, &ImageMetaDialog::tagActivated, this, [this](const QString &tag) {
        addTagToEdit(m_includeEdit, tag); // the search itself waits for "Шукати" (Search)
    });
    const qint64 galleryId = gallery->id;
    const QString root = gallery->rootFolder;
    connect(&dialog, &ImageMetaDialog::fileChanged, this, [this, galleryId, root](const QString &file) {
        fileRewritten(galleryId, root, file);
    });
    connect(&dialog, &ImageMetaDialog::exportRequested, this,
            [this, &dialog, galleryId, root](const QString &destination) {
                exportFile(dialog, galleryId, root, destination);
            });
}

void MainWindow::editImageMeta(int index)
{
    if (!inCollection()) {
        editCollection(index);
        return;
    }
    const Gallery *gallery = currentGallery();
    if (isBusy() || !gallery || index < 0 || index >= m_pageRecords.size()) {
        return;
    }
    const qint64 galleryId = gallery->id;

    if (m_selectedIds.size() > 1) {
        editTagsOfSelection();
        return;
    }
    ImageRecord record = m_pageRecords[index];
    if (m_selectedIds.size() == 1) {
        // One file chosen (maybe on another page): edit that one, wherever the click was.
        const QList<ImageRecord> chosen = Db::imagesByIds(galleryId, m_selectedIds.values());
        if (chosen.isEmpty()) {
            clearSelection(); // it no longer exists
        } else {
            record = chosen.first();
        }
    }
    editSingleImage(galleryId, record);
}

void MainWindow::editSingleImage(qint64 galleryId, const ImageRecord &record)
{
    if (MediaFiles::kindOf(record.relativePath) == MediaFiles::Kind::Other) {
        return; // nothing to do for other files for now
    }

    const QString path = absolutePath(record.relativePath);
    ImageMetaDialog dialog({path}, Db::tagsForImage(record.id),
                           Db::shownTagSections(galleryId, Db::allTags(galleryId)), this);
    wireMetaDialog(dialog);
    dialog.setIsCover(Db::isCollectionCover(galleryId, record.id));
    const int result = dialog.exec();

    if (result == ImageMetaDialog::DeleteRequested) {
        trashImageFile(this, galleryId, record.id, path);
        return;
    }
    if (result != QDialog::Accepted) {
        return;
    }

    QStringList tags = dialog.tags();
    QHash<QString, TagPlace> groups = dialog.groupChanges();
    // Hidden tags while they are not shown: a removal is undone, one typed in is not added, no place change.
    const QStringList guarded = protectedTags(galleryId);
    if (!guarded.isEmpty()) {
        const QStringList stored = Db::tagsForImage(record.id);
        const QStringList typed = dialog.typedWhileConcealing();
        for (const QString &tag : guarded) {
            if (stored.contains(tag) && !tags.contains(tag)) {
                tags << tag;
            } else if (!stored.contains(tag) && typed.contains(tag)) {
                tags.removeAll(tag);
            }
            groups.remove(tag);
        }
    }
    prepareTagGroups(galleryId, groups);
    if (!Db::saveImageMeta(galleryId, record.id, tags)) {
        QMessageBox::warning(this, tr("Помилка БД"), tr("Не вдалося зберегти зміни:\n%1").arg(Db::lastError()));
        return;
    }
    // After the tags: the file is the cover of the collection it is in now.
    if (dialog.coverRequested() && !Db::setCollectionCover(galleryId, record.id)) {
        QMessageBox::warning(this, tr("Помилка БД"), tr("Не вдалося встановити обкладинку:\n%1").arg(Db::lastError()));
    }
    QString fileName = QFileInfo(record.relativePath).fileName();
    // The raw text first: an existing name with a leading space must count as unchanged.
    if (dialog.fileName() != fileName) {
        const QString newName = dialog.fileName().trimmed();
        if (newName != fileName && renameImageFile(galleryId, record, newName)) {
            fileName = newName;
        }
    }
    statusBar()->showMessage(tr("Збережено: %1").arg(fileName), 5000);
    reloadTags();
    loadPage(m_offset); // new tags may have moved the file to another collection
}

void MainWindow::applyGalleryTagEdits(qint64 galleryId, const QHash<QString, TagPlace> &groupChanges,
                                      const QStringList &deleted)
{
    // While hidden tags are not shown, no change of a hidden tag is saved (unless the dialog made it hidden):
    // a change begun before the switch, or one of a hidden tag someone typed in, would give it away.
    const QStringList hidden = Db::hiddenTags(galleryId);
    const QStringList guarded = protectedTags(galleryId);
    QHash<QString, TagPlace> changes;
    for (auto it = groupChanges.cbegin(); it != groupChanges.cend(); ++it) {
        if (guarded.contains(it.key())) {
            continue;
        }
        if (it.value().hidden && !hidden.contains(it.key())) {
            m_madeHidden.insert(it.key()); // hidden by the user here: its changes stay theirs
        }
        changes.insert(it.key(), it.value());
    }
    QStringList deletions = deleted;
    deletions.removeIf([&guarded](const QString &tag) { return guarded.contains(tag); });
    setTagGroups(galleryId, changes);
    deleteTagsFromGallery(galleryId, deletions);
    reloadTags();
    loadPage(m_offset); // a deleted tag may have moved files to other collections
}

void MainWindow::prepareTagGroups(qint64 galleryId, const QHash<QString, TagPlace> &groups)
{
    // Not fatal: the tags are still saved, only their collection is named without the group.
    if (!Db::prepareTagGroups(galleryId, groups)) {
        QMessageBox::warning(this, tr("Помилка БД"), tr("Не вдалося змінити групу тегу:\n%1").arg(Db::lastError()));
    }
}

void MainWindow::setTagGroups(qint64 galleryId, const QHash<QString, TagPlace> &changes)
{
    // After the tags were saved: a new tag exists only now (one no file kept is simply not found).
    for (auto it = changes.cbegin(); it != changes.cend(); ++it) {
        if (!Db::setTagPlace(galleryId, it.key(), it.value())) {
            QMessageBox::warning(this, tr("Помилка БД"), tr("Не вдалося змінити групу тегу:\n%1").arg(Db::lastError()));
            return;
        }
    }
}

void MainWindow::deleteTagsFromGallery(qint64 galleryId, const QStringList &tags)
{
    if (tags.isEmpty()) {
        return;
    }
    if (!Db::deleteTags(galleryId, tags)) {
        QMessageBox::warning(this, tr("Помилка БД"), tr("Не вдалося видалити теги:\n%1").arg(Db::lastError()));
        return;
    }

    // The search must not keep asking for tags that are gone.
    for (QLineEdit *edit : {m_includeEdit, m_excludeEdit}) {
        bool noTags = false;
        QStringList current = parseTags(edit->text(), &noTags);
        const qsizetype before = current.size();
        for (const QString &tag : tags) {
            current.removeAll(tag);
        }
        if (current.size() != before) {
            edit->setText(tagsText(current, noTags));
        }
    }
    for (QStringList *query : {&m_query.include, &m_query.exclude}) {
        for (const QString &tag : tags) {
            query->removeAll(tag);
        }
    }
}

void MainWindow::editTagsOfSelection()
{
    const Gallery *gallery = currentGallery();
    if (!gallery) {
        return;
    }
    const qint64 galleryId = gallery->id;

    // The selection may span pages and searches; files deleted meanwhile drop out.
    const QList<ImageRecord> records = Db::imagesByIds(galleryId, m_selectedIds.values());
    m_selectedIds.clear();
    for (const ImageRecord &rec : records) {
        m_selectedIds.insert(rec.id);
    }
    updateSelectionUi();
    if (records.size() < 2) {
        loadPage(m_offset);
        return;
    }
    editTagsOfImages(galleryId, records);
}

void MainWindow::editTagsOfImages(qint64 galleryId, const QList<ImageRecord> &records)
{
    QStringList paths;
    QList<qint64> ids;
    QStringList common;
    QStringList any; // tags of at least one file
    bool first = true;
    for (const ImageRecord &rec : records) {
        paths << absolutePath(rec.relativePath);
        ids << rec.id;
        const QStringList tags = Db::tagsForImage(rec.id);
        for (const QString &tag : tags) {
            if (!any.contains(tag)) {
                any << tag;
            }
        }
        if (first) {
            common = tags;
            first = false;
        } else {
            common.erase(std::remove_if(common.begin(), common.end(),
                                        [&tags](const QString &t) { return !tags.contains(t); }),
                         common.end());
        }
    }

    ImageMetaDialog dialog(paths, common, Db::shownTagSections(galleryId, Db::allTags(galleryId)), this);
    QStringList partial; // only some of the files have them: the tag picker shows them locked
    for (const QString &tag : std::as_const(any)) {
        if (!common.contains(tag)) {
            partial << tag;
        }
    }
    dialog.setPartialTags(partial);
    wireMetaDialog(dialog);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    QStringList added = dialog.addedTags();
    QStringList removed = dialog.removedTags();
    QHash<QString, TagPlace> groups = dialog.groupChanges();
    // Hidden tags while they are not shown: no removal, none typed in added, no place change.
    const QStringList guarded = protectedTags(galleryId);
    const QStringList typed = dialog.typedWhileConcealing();
    for (const QString &tag : guarded) {
        removed.removeAll(tag);
        if (typed.contains(tag)) {
            added.removeAll(tag);
        }
        groups.remove(tag);
    }
    if (added.isEmpty() && removed.isEmpty()) {
        return;
    }

    prepareTagGroups(galleryId, groups);
    if (!Db::applyTagChanges(galleryId, ids, added, removed)) {
        QMessageBox::warning(this, tr("Помилка БД"), tr("Не вдалося зберегти зміни:\n%1").arg(Db::lastError()));
        return;
    }
    statusBar()->showMessage(tr("Теги оновлено у файлів: %1").arg(ids.size()), 5000);
    reloadTags();
    loadPage(m_offset);
}
