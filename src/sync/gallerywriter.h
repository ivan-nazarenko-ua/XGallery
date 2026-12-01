#ifndef GALLERYWRITER_H
#define GALLERYWRITER_H

#include "core/collections.h"

#include <QDateTime>
#include <QList>
#include <QSqlDatabase>
#include <QString>
#include <QStringList>

namespace FolderSync::detail {

// The gallery side's records, in one transaction.
class GalleryWriter
{
public:
    GalleryWriter(const QSqlDatabase &db, qint64 galleryId) : m_db(db), m_galleryId(galleryId) {}

    bool begin(QString *error);
    bool deleted(qint64 imageId, const QString &sha256, QString *error);
    // Paths are unique per gallery and moves may swap them: the record gets a placeholder path now and its
    // new one in finish(), after every move.
    bool moved(qint64 imageId, const QString &oldPath, const QString &newPath, qint64 mtime, QString *error);
    bool replaced(qint64 imageId, qint64 size, qint64 mtime, const QString &sha256, const QString &oldSha256,
                  QString *error);
    // Recorded in finish(): the path may still be a moved record's old one until then.
    void added(const QString &path, qint64 size, qint64 mtime, const QString &sha256);
    bool finish(QString *error);
    void abort() { m_db.rollback(); }

private:
    struct MovedRecord
    {
        qint64 imageId;
        QString oldPath;
        QString newPath;
        qint64 mtime;
    };
    struct AddedFile
    {
        QString path;
        qint64 size;
        qint64 mtime;
        QString sha256;
    };

    QSqlDatabase m_db;
    qint64 m_galleryId;
    QList<MovedRecord> m_moves;
    QList<AddedFile> m_adds;
    // One timestamp for the whole run, so "newest first" keeps a batch together.
    const qint64 m_addedAt = QDateTime::currentSecsSinceEpoch();
    QList<qint64> m_retagged;
    QList<Collections::Move> m_removals; // deleted records: their collections are touched by sync
    QStringList m_goneContent;
};

} // namespace FolderSync::detail

#endif // GALLERYWRITER_H
