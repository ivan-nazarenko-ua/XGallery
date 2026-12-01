#include "db/migrationsql.h"

#include <QSqlError>

namespace MigrationSteps {

Sql::Sql(QSqlDatabase &db, QString *error)
    : m_db(db)
    , m_q(db)
    , m_error(error)
{
}

bool Sql::exec(const QString &sql)
{
    if (m_q.exec(sql)) {
        return true;
    }
    *m_error = m_q.lastError().text() + "\n" + sql;
    return false;
}

bool Sql::exec()
{
    if (m_q.exec()) {
        return true;
    }
    *m_error = m_q.lastError().text();
    return false;
}

bool Sql::fail(const QString &message)
{
    *m_error = message;
    return false;
}

bool Sql::hasColumn(const QString &table, const QString &column)
{
    QSqlQuery q(m_db);
    if (!q.exec(QString("PRAGMA table_info(%1)").arg(table))) {
        return false;
    }
    while (q.next()) {
        if (q.value(1).toString() == column) {
            return true;
        }
    }
    return false;
}

} // namespace MigrationSteps
