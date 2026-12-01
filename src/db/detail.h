#ifndef DB_DETAIL_H
#define DB_DETAIL_H

#include <QSqlDatabase>
#include <QSqlQuery>
#include <QString>
#include <QStringList>

// Helpers shared by the files of the Db module; not part of its interface (database.h).
namespace Db::detail {

// The text Db::lastError() returns: the last failure of this thread.
QString &lastErrorText();

// Runs the query; on failure keeps the error (and the SQL) in lastErrorText().
bool exec(QSqlQuery &q, const QString &sql);
bool exec(QSqlQuery &q);

// "?,?,?" for n bind values.
QString placeholders(qsizetype n);

// The tags in Db::normalizeTag spelling, without empties and repeats.
QStringList normalized(const QStringList &tags);

// The GUI thread's connection (Db::MainConnection).
QSqlDatabase mainDb();

} // namespace Db::detail

#endif // DB_DETAIL_H
