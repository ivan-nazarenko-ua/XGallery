#ifndef TAGPICKERDIALOG_H
#define TAGPICKERDIALOG_H

#include "db/database.h"

#include <QDialog>
#include <QHash>
#include <QList>
#include <QStringList>

class QCheckBox;
class QGridLayout;
class QLineEdit;
class QScrollArea;

// Chooses tags for the metadata dialog: a list of new ones and checkboxes of the gallery's tags,
// group by group (a group's name takes a cell before its tags). The file's tags are ticked;
// clearing one takes it off the file. Tags only some files of a bulk edit have are locked.
// Nothing is written to the DB here: the caller takes the result on accepted() and writes the gallery-wide
// part (deleted tags, group changes) at once.
class TagPickerDialog : public QDialog
{
    Q_OBJECT

public:
    // sections: every tag to show; assignedTags: the file's (or the common) tags;
    // partialTags: bulk edit, tags some of the files have; collectionCounts: shown as "tag (N)",
    // N = collections of the gallery with the tag (0 when absent, e.g. a new tag).
    TagPickerDialog(const QList<TagSection> &sections, const QStringList &assignedTags,
                    const QStringList &partialTags, const QHash<QString, int> &collectionCounts,
                    QWidget *parent = nullptr);

    // The file's tags changed in the metadata dialog meanwhile: boxes the user hasn't touched follow.
    void setAssignedTags(const QStringList &tags);

    // Turns on the "Прихований" (Hidden) item and the "Група" (Group) submenu of the right-click menu. groups: all groups of the
    // gallery, by position; pending: places chosen earlier and not saved yet (tag → group + hidden), shown as made.
    void setTagGroups(const QList<TagGroup> &groups, const QHash<QString, TagPlace> &pending = {});

    QStringList addedTags() const;   // ticked here, the file didn't have them (new tags included)
    QStringList removedTags() const; // the file had them, cleared here
    QStringList deletedTags() const; // gallery tags the user asked to delete everywhere
    // Showing hidden tags was switched off (or on again): the hidden tags leave the table (their state is kept)
    // or come back. A hidden tag typed into "Нові теги" (New tags) meanwhile is shown among the ordinary ones.
    void setConcealHidden(bool conceal);
    // Hidden tags were switched on while this window shows a list made without them: the gallery's tags it
    // doesn't show yet are added in their place (a tag deleted here stays away).
    void addMissingTags(const QList<TagSection> &sections);
    // Tags typed into "Нові теги" (New tags) while hidden tags were concealed: the caller saves no change of a hidden tag
    // among them (whoever typed it must not learn that it exists).
    QStringList typedWhileConcealing() const { return m_typedWhileConcealing; }
    // Tags shown in another place (group, hidden or not) than the sections given to the constructor.
    QHash<QString, TagPlace> groupChanges() const;

public slots:
    void accept() override;

private:
    struct Entry
    {
        QString tag;
        QCheckBox *box = nullptr;
        bool inDatabase = false;   // false: typed here, only leaves this window when removed
        bool initiallyChecked = false; // the file has it: unticking removes it
        TagPlace place;         // the group it is shown in (0 = none) and whether it is hidden
        TagPlace originalPlace; // the place it came with
    };

    Entry makeEntry(const QString &tag, bool inDatabase);
    QWidget *groupLabel(qint64 groupId); // made on first use
    // Shows the file's state of the tag: ticked, cleared or (partial) locked.
    void syncEntry(Entry &entry);
    static bool isTouched(const Entry &entry);
    bool addTagsFromField(); // false: the text has a forbidden character, nothing was added
    qsizetype indexOf(const QCheckBox *box) const;
    void showTagMenu(QCheckBox *box, const QPoint &pos);
    void confirmDelete(QCheckBox *box);
    void moveTo(QCheckBox *box, const TagPlace &place);
    // Inserts the entry into its group: ordinary tags before hidden ones, groups in their order,
    // the tags of one group alphabetically.
    void insertEntry(const Entry &entry);
    int groupRank(qint64 groupId) const; // -1 = no group
    int placeRank(const TagPlace &place) const;
    void layoutEntries();
    bool isConcealed(const Entry &entry) const { return m_concealHidden && entry.place.hidden; }
    bool eventFilter(QObject *watched, QEvent *event) override;

    QStringList m_assignedTags;
    QStringList m_partialTags;
    QHash<QString, int> m_collectionCounts;
    QStringList m_deletedTags;
    bool m_groupsEditable = false; // setTagGroups was called
    bool m_concealHidden = false;  // entries whose place is hidden are not shown
    QStringList m_typedWhileConcealing;
    QList<qint64> m_groupOrder;           // group ids by position
    QHash<qint64, QString> m_groupNames;
    QHash<qint64, QWidget *> m_groupLabels;
    QWidget *m_hiddenLabel = nullptr; // "Приховані теги" (Hidden tags), before the first hidden tag
    QList<Entry> m_entries; // the tags in display order: no group first, then group by group; hidden ones last
    QLineEdit *m_newTagsEdit;
    QScrollArea *m_scrollArea;
    QGridLayout *m_grid;
    int m_columns = 6; // follows the window width (eventFilter)
};

#endif // TAGPICKERDIALOG_H
