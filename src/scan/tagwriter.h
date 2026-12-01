#ifndef TAGWRITER_H
#define TAGWRITER_H

#include <QHash>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QString>
#include <QStringList>

namespace Scanner::detail {

// Links tags to file records in bulk (rescan, import), creating tags on first use and caching their ids.
class TagWriter
{
public:
    TagWriter(const QSqlDatabase &db, qint64 galleryId);

    // Only adds links: tags the user removed/added by hand on an existing image stay as they are.
    bool addTags(qint64 imageId, const QStringList &tags, QString *error);

private:
    qint64 tagIdFor(const QString &tag, QString *error);
    static bool fail(const QSqlQuery &q, QString *error);

    qint64 m_galleryId;
    QSqlQuery m_insertTag;
    QSqlQuery m_selectTag;
    QSqlQuery m_link;
    QHash<QString, qint64> m_cache;
};

} // namespace Scanner::detail

#endif // TAGWRITER_H
