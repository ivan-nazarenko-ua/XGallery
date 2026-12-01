#ifndef MIGRATIONSQL_H
#define MIGRATIONSQL_H

#include <QSqlDatabase>
#include <QSqlQuery>
#include <QString>

namespace MigrationSteps {

// What one migration step works with: the database, a query and the step's error sink.
class Sql
{
public:
    Sql(QSqlDatabase &db, QString *error);

    QSqlDatabase &db() { return m_db; }
    QSqlQuery &query() { return m_q; }

    // Run the SQL (or the prepared query); on failure the error goes to the sink and false is returned.
    bool exec(const QString &sql);
    bool exec();
    // Puts the message into the sink; returns false, so a step can `return s.fail(...)`.
    bool fail(const QString &message);
    bool hasColumn(const QString &table, const QString &column);

private:
    QSqlDatabase &m_db;
    QSqlQuery m_q;
    QString *m_error;
};

} // namespace MigrationSteps

#endif // MIGRATIONSQL_H
