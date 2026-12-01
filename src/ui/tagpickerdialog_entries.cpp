#include "db/database.h"
#include "ui/tagpickerdialog.h"
#include "ui/widgets/wrappedtext.h"
#include "ui/widgets/wrappinglabel.h"

#include <QActionGroup>
#include <QCheckBox>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

// The entries of the table: their right-click menu, moving between groups, the layout.

qsizetype TagPickerDialog::indexOf(const QCheckBox *box) const
{
    for (qsizetype i = 0; i < m_entries.size(); ++i) {
        if (m_entries.at(i).box == box) {
            return i;
        }
    }
    return -1;
}

void TagPickerDialog::showTagMenu(QCheckBox *box, const QPoint &pos)
{
    const qsizetype index = indexOf(box);
    if (index < 0) {
        return;
    }
    const Entry &entry = m_entries.at(index);

    QMenu menu(this);
    menu.addAction(tr("Видалити…"), this, [this, box] { confirmDelete(box); });

    if (m_groupsEditable) {
        // As in the main window's tag list.
        const TagPlace current = entry.place;
        QAction *hiddenAction = menu.addAction(tr("Прихований"));
        hiddenAction->setCheckable(true);
        hiddenAction->setChecked(current.hidden);
        connect(hiddenAction, &QAction::triggered, this, [this, box, current](bool hidden) {
            moveTo(box, {current.groupId, hidden});
        });

        // One exclusive choice, the group the tag is shown in ticked.
        QMenu *groupMenu = menu.addMenu(tr("Група"));
        auto *choices = new QActionGroup(groupMenu);
        const auto addChoice = [&](const QString &text, qint64 groupId) {
            QAction *action = groupMenu->addAction(text);
            action->setCheckable(true);
            action->setChecked(groupId == current.groupId);
            choices->addAction(action);
            connect(action, &QAction::triggered, this, [this, box, groupId, current] {
                moveTo(box, {groupId, current.hidden});
            });
        };
        addChoice(tr("Без групи"), 0);
        if (!m_groupOrder.isEmpty()) {
            groupMenu->addSeparator();
        }
        for (const qint64 groupId : std::as_const(m_groupOrder)) {
            addChoice(QString(m_groupNames.value(groupId)).replace('&', "&&"), groupId); // '&' would be a mnemonic
        }
    }
    menu.exec(box->mapToGlobal(pos));
}

void TagPickerDialog::moveTo(QCheckBox *box, const TagPlace &place)
{
    const qsizetype index = indexOf(box);
    if (index < 0 || m_entries.at(index).place == place) {
        return;
    }
    Entry entry = m_entries.takeAt(index);
    entry.place = place;
    insertEntry(entry);
    layoutEntries();
    // Show where it went (once the scroll area has taken the new layout).
    QTimer::singleShot(0, this, [this, target = QPointer<QCheckBox>(box)] {
        if (target) {
            m_scrollArea->ensureWidgetVisible(target);
        }
    });
}

int TagPickerDialog::groupRank(qint64 groupId) const
{
    if (groupId == 0) {
        return -1;
    }
    const qsizetype rank = m_groupOrder.indexOf(groupId);
    return rank >= 0 ? int(rank) : int(m_groupOrder.size()); // unknown: last
}

int TagPickerDialog::placeRank(const TagPlace &place) const
{
    // Hidden tags after all the ordinary ones: past every group rank (-1 to m_groupOrder.size()).
    return groupRank(place.groupId) + (place.hidden ? int(m_groupOrder.size()) + 2 : 0);
}

void TagPickerDialog::insertEntry(const Entry &entry)
{
    const int rank = placeRank(entry.place);
    const auto place = std::find_if(m_entries.cbegin(), m_entries.cend(), [&](const Entry &other) {
        const int otherRank = placeRank(other.place);
        return otherRank > rank
               || (otherRank == rank && QString::compare(entry.tag, other.tag, Qt::CaseInsensitive) < 0);
    });
    m_entries.insert(std::distance(m_entries.cbegin(), place), entry);
}

void TagPickerDialog::confirmDelete(QCheckBox *box)
{
    const qsizetype index = indexOf(box);
    if (index < 0) {
        return;
    }
    const Entry entry = m_entries.at(index);

    const QString text = entry.inDatabase
        ? tr("Ви впевнені, що хочете видалити тег «%1» з усіх файлів галереї?\n\n"
             "Видалення відбудеться, коли ви натиснете «Зберегти» в цьому вікні.").arg(entry.tag)
        : tr("Прибрати новий тег «%1» зі списку?").arg(entry.tag);
    QMessageBox question(QMessageBox::Warning, tr("Видалити тег"), text, QMessageBox::NoButton, this);
    QPushButton *yes = question.addButton(tr("Видалити"), QMessageBox::DestructiveRole);
    QPushButton *no = question.addButton(tr("Скасувати"), QMessageBox::RejectRole);
    question.setDefaultButton(no);
    question.exec();
    if (question.clickedButton() != yes) {
        return;
    }

    if (entry.inDatabase) {
        m_deletedTags << entry.tag;
    }
    m_entries.removeAt(index);
    entry.box->hide();
    entry.box->deleteLater(); // we are inside its context menu
    layoutEntries();
}

void TagPickerDialog::layoutEntries()
{
    // Equal columns: only the ones in use stretch (an empty stretching column would still take space).
    for (int column = 0; column < qMax(m_columns, m_grid->columnCount()); ++column) {
        m_grid->setColumnStretch(column, column < m_columns ? 1 : 0);
    }
    while (QLayoutItem *item = m_grid->takeAt(0)) {
        delete item; // the widget stays, only its place in the grid goes
    }
    // A group's name only while some tag of the group is shown: it takes a cell before them.
    for (QWidget *label : std::as_const(m_groupLabels)) {
        label->hide();
    }
    if (m_hiddenLabel) {
        m_hiddenLabel->hide();
    }
    int cell = 0;
    TagPlace group;
    bool hiddenLabelShown = false;
    for (const Entry &entry : std::as_const(m_entries)) {
        if (isConcealed(entry)) {
            entry.box->hide();
            continue;
        }
        entry.box->show();
        if (entry.place != group) {
            group = entry.place;
            // Every group starts a new row.
            if (cell % m_columns != 0) {
                cell += m_columns - cell % m_columns;
            }
            if (group.hidden && !hiddenLabelShown) {
                // The hidden tags start under a title of their own, a whole row wide.
                if (!m_hiddenLabel) {
                    m_hiddenLabel = new WrappingLabel(tr("Приховані теги"), m_scrollArea->widget());
                    QFont font = m_hiddenLabel->font();
                    font.setBold(true);
                    font.setItalic(true);
                    m_hiddenLabel->setFont(font);
                }
                m_grid->addWidget(m_hiddenLabel, cell / m_columns, 0, 1, m_columns);
                m_hiddenLabel->show();
                cell += m_columns;
                hiddenLabelShown = true;
            }
            if (group.groupId != 0) {
                QWidget *label = groupLabel(group.groupId);
                m_grid->addWidget(label, cell / m_columns, cell % m_columns);
                label->show();
                ++cell;
            }
        }
        m_grid->addWidget(entry.box, cell / m_columns, cell % m_columns);
        ++cell;
    }
}
