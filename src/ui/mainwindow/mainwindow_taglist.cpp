#include "download/downloaddialog.h"
#include "ui/collectiondialog.h"
#include "ui/duplicatesdialog.h"
#include "ui/gallerydialog.h"
#include "ui/imagemetadialog.h"
#include "ui/mainwindow/mainwindow.h"
#include "ui/mainwindow/roomcheck.h"
#include "ui/trashprompt.h"
#include "ui/widgets/wrappedtext.h"

#include <QActionGroup>
#include <QCheckBox>
#include <QInputDialog>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QScrollBar>
#include <QStatusBar>
#include <QtConcurrent>

// The tag list: groups, hidden tags, its right-click menu.

void MainWindow::showTagMenu(const QPoint &pos)
{
    QListWidgetItem *item = m_tagList->itemAt(pos);
    const Gallery *gallery = currentGallery();
    if (!item || !gallery || item->data(GroupHeaderRole).toBool()) {
        return;
    }
    const QString tag = item->text();
    QMenu menu(this);
    menu.addAction(tr("Додати до «Містить»"), this, [this, tag] {
        addTagToEdit(m_includeEdit, tag);
        applySearch();
    });
    menu.addAction(tr("Додати до «Не містить»"), this, [this, tag] {
        addTagToEdit(m_excludeEdit, tag);
        applySearch();
    });
    if (!item->data(Qt::UserRole).toBool()) { // the service entry has a fixed name
        menu.addSeparator();
        menu.addAction(tr("Перейменувати…"), this, [this, tag] { renameTag(tag); });

        QAction *hiddenAction = menu.addAction(tr("Прихований"));
        hiddenAction->setCheckable(true);
        hiddenAction->setChecked(item->data(TagHiddenRole).toBool());
        connect(hiddenAction, &QAction::triggered, this, [this, tag](bool hidden) { setTagHidden(tag, hidden); });

        // One group per tag: checkable items of one exclusive group, the current one ticked.
        QMenu *groupMenu = menu.addMenu(tr("Група"));
        auto *choices = new QActionGroup(groupMenu);
        const qint64 current = item->data(TagGroupRole).toLongLong();
        const auto addChoice = [&](const QString &text, qint64 groupId) {
            QAction *action = groupMenu->addAction(text);
            action->setCheckable(true);
            action->setChecked(groupId == current);
            choices->addAction(action);
            connect(action, &QAction::triggered, this, [this, tag, groupId] { setTagGroup(tag, groupId); });
        };
        addChoice(tr("Без групи"), 0);
        const QList<TagGroup> groups = Db::tagGroups(gallery->id);
        if (!groups.isEmpty()) {
            groupMenu->addSeparator();
        }
        for (const TagGroup &group : groups) {
            addChoice(QString(group.name).replace('&', "&&"), group.id); // '&' would be a mnemonic
        }
    }
    menu.exec(m_tagList->viewport()->mapToGlobal(pos));
}

void MainWindow::renameTag(const QString &oldName)
{
    const Gallery *gallery = currentGallery();
    if (isBusy() || !gallery) {
        return;
    }
    const qint64 galleryId = gallery->id;

    QString text = oldName;
    for (;;) {
        bool ok = false;
        text = QInputDialog::getText(this, tr("Перейменувати тег"), tr("Нова назва тегу «%1»:").arg(oldName),
                                     QLineEdit::Normal, text, &ok);
        if (!ok) {
            return;
        }
        const QString newName = Db::normalizeTag(text);
        if (newName.isEmpty() || newName == oldName) {
            return; // nothing to change
        }
        if (!Db::isValidTagName(newName)) {
            QMessageBox::warning(this, tr("Перейменувати тег"), tr("Назва тегу не може містити символи «,», «<», «>», «/» і «\\»."));
            continue;
        }
        if (hidesHiddenTags() && Db::hiddenTags(galleryId).contains(newName)) {
            return; // "already exists" would give a hidden tag away: nothing happens, like a glitch
        }
        if (Db::allTags(galleryId).contains(newName)) {
            QMessageBox::warning(this, tr("Перейменувати тег"),
                                 tr("Тег «%1» вже існує. Перейменування скасовано.").arg(newName));
            return;
        }
        if (!Db::renameTag(galleryId, oldName, newName)) {
            QMessageBox::warning(this, tr("Помилка БД"), tr("Не вдалося перейменувати тег:\n%1").arg(Db::lastError()));
            return;
        }

        // Keep the search fields pointing at the same tag.
        for (QLineEdit *edit : {m_includeEdit, m_excludeEdit}) {
            bool noTags = false;
            QStringList tags = parseTags(edit->text(), &noTags);
            const qsizetype i = tags.indexOf(oldName);
            if (i >= 0) {
                tags[i] = newName;
                edit->setText(tagsText(tags, noTags));
            }
        }
        for (QStringList *tags : {&m_query.include, &m_query.exclude}) {
            const qsizetype i = tags->indexOf(oldName);
            if (i >= 0) {
                (*tags)[i] = newName;
            }
        }

        statusBar()->showMessage(tr("Тег «%1» перейменовано на «%2»").arg(oldName, newName), 5000);
        reloadTags();
        loadPage(m_offset);
        return;
    }
}

void MainWindow::reloadTags()
{
    m_tagList->clear();
    const Gallery *gallery = currentGallery();
    if (!gallery) {
        return;
    }

    // Service tag: always on top, always present (also with "hide foreign tags" or the tag filter), not stored in the DB.
    auto *noTags = new QListWidgetItem(noTagsDisplayName(), m_tagList);
    QFont font = noTags->font();
    font.setBold(true);
    noTags->setFont(font);
    noTags->setBackground(noTagsBackground());
    noTags->setToolTip(tr("Зображення, у яких немає жодного тегу"));
    noTags->setData(Qt::UserRole, true); // marks the service entry

    const QStringList tags = m_hideForeignTagsCheck->isChecked() ? Db::tagsOfSearch(gallery->id, searchQuery())
                                                                 : Db::allTags(gallery->id);
    // Tags without a group first, then the groups in the order set in the gallery dialog,
    // each after a header that can't be selected and doesn't look like a tag. Hidden tags the same way,
    // after all the others, under a header of their own.
    const QList<TagSection> sections = Db::shownTagSections(gallery->id, tags); // hidden ones only in "all tags" mode
    bool hiddenHeaderAdded = false;
    for (const TagSection &section : sections) {
        if (section.hidden && !hiddenHeaderAdded) {
            auto *header = new QListWidgetItem(tr("Приховані теги"), m_tagList);
            header->setFlags(Qt::NoItemFlags);
            header->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
            QFont headerFont = header->font();
            headerFont.setBold(true);
            header->setFont(headerFont);
            header->setToolTip(tr("Пошук не знаходить файлів із цими тегами, коли показ прихованих тегів вимкнено (F12)"));
            header->setData(GroupHeaderRole, true);
            header->setData(HiddenHeaderRole, true);
            hiddenHeaderAdded = true;
        }
        if (section.groupId != 0) {
            auto *header = new QListWidgetItem(QStringLiteral("— %1 —").arg(section.groupName), m_tagList);
            header->setFlags(Qt::NoItemFlags); // grey, not selectable, no double click
            // Left, like the tags: centring uses the width of the widest entry, which may be wider
            // than the visible part of the list, and the name was cut off at its right edge.
            header->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
            QFont headerFont = header->font();
            headerFont.setBold(true);
            headerFont.setItalic(true);
            header->setFont(headerFont);
            header->setToolTip(tr("Група тегів «%1»").arg(section.groupName));
            header->setData(GroupHeaderRole, true);
        }
        for (const QString &tag : section.tags) {
            auto *item = new QListWidgetItem(tag, m_tagList);
            item->setData(TagGroupRole, section.groupId);
            item->setData(TagHiddenRole, section.hidden);
        }
    }
    applyTagFilter();
}

void MainWindow::applyTagFilter()
{
    const QString text = m_tagFilterEdit->text();
    QListWidgetItem *header = nullptr; // of the group being walked
    bool groupShown = false;
    QListWidgetItem *hiddenHeader = nullptr; // "Приховані теги" (Hidden tags)
    bool hiddenShown = false;
    for (int i = 0; i < m_tagList->count(); ++i) {
        QListWidgetItem *item = m_tagList->item(i);
        if (item->data(GroupHeaderRole).toBool()) {
            if (header) {
                header->setHidden(!groupShown);
            }
            const bool isHiddenHeader = item->data(HiddenHeaderRole).toBool();
            header = isHiddenHeader ? nullptr : item; // the hidden tags without a group follow it directly
            if (isHiddenHeader) {
                hiddenHeader = item;
            }
            groupShown = false;
            continue;
        }
        const bool isServiceEntry = item->data(Qt::UserRole).toBool(); // never filtered out
        const bool shown = isServiceEntry || item->text().contains(text, Qt::CaseInsensitive);
        item->setHidden(!shown);
        groupShown = groupShown || shown;
        hiddenShown = hiddenShown || (shown && item->data(TagHiddenRole).toBool());
    }
    if (header) {
        header->setHidden(!groupShown); // a header stays only while some tag of its group is shown
    }
    if (hiddenHeader) {
        hiddenHeader->setHidden(!hiddenShown);
    }
}

void MainWindow::setTagGroup(const QString &tag, qint64 groupId)
{
    const Gallery *gallery = currentGallery();
    if (isBusy() || !gallery) {
        return;
    }
    if (!Db::setTagGroup(gallery->id, tag, groupId)) {
        QMessageBox::warning(this, tr("Помилка БД"), tr("Не вдалося змінити групу тегу:\n%1").arg(Db::lastError()));
        return;
    }
    // The list keeps its scroll position: sorting many tags into groups one by one must not make
    // the user search for the place they were at. (No current item: that would scroll to it.)
    const int scroll = m_tagList->verticalScrollBar()->value();
    reloadTags();
    m_tagList->doItemsLayout(); // the layout is delayed otherwise, and the scroll range with it
    m_tagList->verticalScrollBar()->setValue(scroll);
}

void MainWindow::setTagHidden(const QString &tag, bool hidden)
{
    const Gallery *gallery = currentGallery();
    if (isBusy() || !gallery) {
        return;
    }
    if (!Db::setTagHidden(gallery->id, tag, hidden)) {
        QMessageBox::warning(this, tr("Помилка БД"), tr("Не вдалося змінити тег:\n%1").arg(Db::lastError()));
        return;
    }
    // As with groups: the list keeps its scroll position.
    const int scroll = m_tagList->verticalScrollBar()->value();
    reloadTags();
    m_tagList->doItemsLayout();
    m_tagList->verticalScrollBar()->setValue(scroll);
    if (hidesHiddenTags()) {
        loadPage(m_offset); // its files leave (or come back to) the search result
    }
}
