#include "core/collections.h"
#include "db/database.h"
#include "db/detail.h"

#include <QHash>
#include <QSet>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

// Tag groups and where a tag is shown (group, hidden).

namespace Db {

using namespace detail;

QList<TagGroup> tagGroups(qint64 galleryId)
{
    QList<TagGroup> groups;
    QSqlQuery q(mainDb());
    q.prepare("SELECT id, name FROM tag_groups WHERE gallery_id = ? ORDER BY position, id");
    q.addBindValue(galleryId);
    if (exec(q)) {
        while (q.next()) {
            groups.append({q.value(0).toLongLong(), q.value(1).toString()});
        }
    }
    return groups;
}

bool saveTagGroups(qint64 galleryId, const QList<TagGroup> &groups)
{
    QSqlDatabase db = mainDb();
    if (!db.transaction()) {
        lastErrorText() = db.lastError().text();
        return false;
    }
    const bool ok = [&] {
        QSet<qint64> kept;
        for (const TagGroup &group : groups) {
            if (group.id != 0) {
                kept.insert(group.id);
            }
        }
        QSqlQuery q(db);
        q.prepare("SELECT id FROM tag_groups WHERE gallery_id = ?");
        q.addBindValue(galleryId);
        if (!exec(q)) {
            return false;
        }
        QList<qint64> removed;
        while (q.next()) {
            if (!kept.contains(q.value(0).toLongLong())) {
                removed << q.value(0).toLongLong();
            }
        }
        q.finish();
        for (const qint64 id : std::as_const(removed)) {
            // ON DELETE SET NULL does the same; explicit, so it doesn't depend on the pragma.
            q.prepare("UPDATE tags SET group_id = NULL WHERE group_id = ?");
            q.addBindValue(id);
            if (!exec(q)) {
                return false;
            }
            q.prepare("DELETE FROM tag_groups WHERE id = ?");
            q.addBindValue(id);
            if (!exec(q)) {
                return false;
            }
        }
        for (int position = 0; position < groups.size(); ++position) {
            const TagGroup &group = groups.at(position);
            if (group.id != 0) {
                q.prepare("UPDATE tag_groups SET name = ?, position = ? WHERE id = ? AND gallery_id = ?");
                q.addBindValue(group.name);
                q.addBindValue(position);
                q.addBindValue(group.id);
                q.addBindValue(galleryId);
            } else {
                q.prepare("INSERT INTO tag_groups(gallery_id, name, position) VALUES(?, ?, ?)");
                q.addBindValue(galleryId);
                q.addBindValue(group.name);
                q.addBindValue(position);
            }
            if (!exec(q)) {
                return false;
            }
        }
        return true;
    }();
    if (ok && db.commit()) {
        return true;
    }
    if (ok) {
        lastErrorText() = db.lastError().text();
    }
    db.rollback();
    return false;
}

bool setTagGroup(qint64 galleryId, const QString &tag, qint64 groupId)
{
    QSqlQuery q(mainDb());
    q.prepare("UPDATE tags SET group_id = ? WHERE gallery_id = ? AND name = ?");
    q.addBindValue(groupId != 0 ? QVariant(groupId) : QVariant(QMetaType::fromType<qint64>()));
    q.addBindValue(galleryId);
    q.addBindValue(tag);
    return exec(q);
}

bool setTagHidden(qint64 galleryId, const QString &tag, bool hidden)
{
    QSqlQuery q(mainDb());
    q.prepare("UPDATE tags SET hidden = ? WHERE gallery_id = ? AND name = ?");
    q.addBindValue(hidden ? 1 : 0);
    q.addBindValue(galleryId);
    q.addBindValue(tag);
    return exec(q);
}

bool setTagPlace(qint64 galleryId, const QString &tag, const TagPlace &place)
{
    QSqlQuery q(mainDb());
    q.prepare("UPDATE tags SET group_id = ?, hidden = ? WHERE gallery_id = ? AND name = ?");
    q.addBindValue(place.groupId != 0 ? QVariant(place.groupId) : QVariant(QMetaType::fromType<qint64>()));
    q.addBindValue(place.hidden ? 1 : 0);
    q.addBindValue(galleryId);
    q.addBindValue(tag);
    return exec(q);
}

bool prepareTagGroups(qint64 galleryId, const QHash<QString, TagPlace> &places)
{
    if (places.isEmpty()) {
        return true;
    }
    QSqlDatabase db = mainDb();
    if (!db.transaction()) {
        lastErrorText() = db.lastError().text();
        return false;
    }
    const bool ok = [&] {
        QSqlQuery insert(db), update(db);
        insert.prepare("INSERT OR IGNORE INTO tags(gallery_id, name) VALUES(?, ?)");
        update.prepare("UPDATE tags SET group_id = ?, hidden = ? WHERE gallery_id = ? AND name = ?");
        for (auto it = places.cbegin(); it != places.cend(); ++it) {
            const QString tag = normalizeTag(it.key());
            if (tag.isEmpty()) {
                continue;
            }
            insert.addBindValue(galleryId);
            insert.addBindValue(tag);
            if (!exec(insert)) {
                return false;
            }
            const TagPlace &place = it.value();
            update.addBindValue(place.groupId != 0 ? QVariant(place.groupId) : QVariant(QMetaType::fromType<qint64>()));
            update.addBindValue(place.hidden ? 1 : 0);
            update.addBindValue(galleryId);
            update.addBindValue(tag);
            if (!exec(update)) {
                return false;
            }
        }
        return true;
    }();
    if (ok && db.commit()) {
        return true;
    }
    if (ok) {
        lastErrorText() = db.lastError().text();
    }
    db.rollback();
    return false;
}

QString defaultCollectionName(qint64 galleryId, const QString &virtualPath)
{
    QHash<QString, int> ranks;
    Collections::groupRanks(mainDb(), galleryId, &ranks, &lastErrorText()); // on an error: as if no groups
    return Collections::defaultName(virtualPath, ranks);
}

QList<TagSection> tagSections(qint64 galleryId, const QStringList &tags)
{
    QHash<QString, qint64> groupOf;
    QSet<QString> hidden;
    QSqlQuery q(mainDb());
    q.prepare("SELECT name, group_id, hidden FROM tags WHERE gallery_id = ? AND (group_id IS NOT NULL OR hidden <> 0)");
    q.addBindValue(galleryId);
    if (exec(q)) {
        while (q.next()) {
            if (!q.value(1).isNull()) {
                groupOf.insert(q.value(0).toString(), q.value(1).toLongLong());
            }
            if (q.value(2).toBool()) {
                hidden.insert(q.value(0).toString());
            }
        }
    }

    // The ordinary sections, then the same ones again for the hidden tags.
    const QList<TagGroup> groups = tagGroups(galleryId);
    QList<TagSection> sections;
    QHash<qint64, qsizetype> indexOf[2];
    for (const bool isHidden : {false, true}) {
        indexOf[isHidden].insert(0, sections.size());
        sections.append({0, {}, {}, isHidden});
        for (const TagGroup &group : groups) {
            indexOf[isHidden].insert(group.id, sections.size());
            sections.append({group.id, group.name, {}, isHidden});
        }
    }
    for (const QString &tag : tags) {
        const QHash<qint64, qsizetype> &index = indexOf[hidden.contains(tag)];
        sections[index.value(groupOf.value(tag), index.value(0))].tags << tag;
    }
    sections.removeIf([](const TagSection &section) { return section.tags.isEmpty(); });
    return sections;
}

QList<TagSection> shownTagSections(qint64 galleryId, const QStringList &tags)
{
    QList<TagSection> sections = tagSections(galleryId, tags);
    QSqlQuery q(mainDb());
    q.prepare("SELECT show_hidden_tags FROM galleries WHERE id = ?");
    q.addBindValue(galleryId);
    if (exec(q) && q.next() && !q.value(0).toBool()) {
        sections.removeIf([](const TagSection &section) { return section.hidden; });
    }
    return sections;
}

} // namespace Db
