#include "db/migrations.h"

#include "db/migrationsteps.h"

#include <QCoreApplication>
#include <QList>
#include <QSqlError>
#include <QSqlQuery>

struct Migrations::Step
{
    bool (*apply)(MigrationSteps::Sql &);
    bool needsForeignKeysOff; // table rebuilds must not trigger cascades
};

namespace {

// Index i migrates from version i to i + 1. Append only.
const QList<Migrations::Step> &steps()
{
    using namespace MigrationSteps;
    static const QList<Migrations::Step> list = {
        {toV1Galleries, true},
        {toV2RatingAndName, false},
        {toV3AllowUpscale, false},
        {toV4NoCommasInTags, false},
        {toV5NormalizedTags, false},
        {toV6VirtualPath, false},
        {toV7DigitsLast, false},
        {toV8UnderscoreIsSpace, false},
        {toV9Collections, false},
        {toV10CollectionNameKey, false},
        {toV11TagGroups, false},
        {toV12DownloadProfiles, false},
        {toV13GallerySettings, false},
        {toV14ManualNames, false},
        {toV15IgnoredDuplicates, false},
        {toV16DownloadAttempts, false},
        {toV17UpdatedAt, false},
        {toV18HiddenTags, false},
    };
    return list;
}

} // namespace

int Migrations::latestVersion()
{
    return int(steps().size());
}

bool Migrations::run(QSqlDatabase &db, QString *error)
{
    QSqlQuery q(db);
    if (!q.exec("PRAGMA user_version") || !q.next()) {
        *error = q.lastError().text();
        return false;
    }
    const int version = q.value(0).toInt();
    q.finish();

    // Made by a newer version of the program: its tables may differ in ways this one doesn't know,
    // and writing to it could spoil it for that version. Not opened at all.
    if (version > latestVersion()) {
        *error = QCoreApplication::translate("Migrations",
                                             "Базу даних оновила новіша версія програми (схема %1, ця версія знає "
                                             "лише до %2). Встанови новішу версію XGallery.")
                     .arg(version)
                     .arg(latestVersion());
        return false;
    }

    for (int v = version; v < latestVersion(); ++v) {
        if (!runStep(db, steps().at(v), v + 1, error)) {
            return false;
        }
    }

    if (!q.exec("PRAGMA foreign_keys = ON")) {
        *error = q.lastError().text();
        return false;
    }
    return true;
}

bool Migrations::runStep(QSqlDatabase &db, const Step &step, int toVersion, QString *error)
{
    QSqlQuery q(db);
    // Can't be changed inside a transaction, so it is set before.
    if (!q.exec(QString("PRAGMA foreign_keys = %1").arg(step.needsForeignKeysOff ? "OFF" : "ON"))) {
        *error = q.lastError().text();
        return false;
    }
    if (!db.transaction()) {
        *error = db.lastError().text();
        return false;
    }

    bool ok = false;
    {
        MigrationSteps::Sql s(db, error);
        ok = step.apply(s) && s.exec(QString("PRAGMA user_version = %1").arg(toVersion));
    }
    if (ok && db.commit()) {
        return true;
    }

    if (error->isEmpty()) {
        *error = db.lastError().text();
    }
    *error = QCoreApplication::translate("Migrations", "Міграція БД до версії %1 не вдалася: %2")
                 .arg(toVersion)
                 .arg(*error);
    db.rollback();
    return false;
}
