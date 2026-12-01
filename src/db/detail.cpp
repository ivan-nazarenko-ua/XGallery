#include "db/detail.h"

#include "db/database.h"

#include <QSqlError>

namespace Db::detail {

QString &lastErrorText()
{
    thread_local QString text;
    return text;
}

bool exec(QSqlQuery &q, const QString &sql)
{
    if (!q.exec(sql)) {
        lastErrorText() = q.lastError().text() + "\n" + sql;
        return false;
    }
    return true;
}

bool exec(QSqlQuery &q)
{
    if (!q.exec()) {
        lastErrorText() = q.lastError().text();
        return false;
    }
    return true;
}

QString placeholders(qsizetype n)
{
    QStringList list;
    for (qsizetype i = 0; i < n; ++i) {
        list << "?";
    }
    return list.join(',');
}

QStringList normalized(const QStringList &tags)
{
    QStringList out;
    for (const QString &t : tags) {
        const QString s = Db::normalizeTag(t);
        if (!s.isEmpty() && !out.contains(s)) {
            out << s;
        }
    }
    return out;
}

QSqlDatabase mainDb()
{
    return QSqlDatabase::database(Db::MainConnection);
}

} // namespace Db::detail
