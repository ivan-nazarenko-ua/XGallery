#include "ui/mainwindow/roomcheck.h"

#include "core/freespace.h"
#include "db/database.h"

#include <QCoreApplication>
#include <QDir>
#include <QHash>
#include <QLocale>
#include <QMessageBox>

#include <algorithm>

bool confirmRoom(QWidget *parent, const QString &title, const QList<QPair<QString, qint64>> &needs,
                 const QString &note)
{
    QList<QPair<QString, qint64>> drives; // drive -> bytes, in the order given
    QHash<QString, QString> folderOf;     // a folder on that drive, to ask for its room
    for (const auto &[path, bytes] : needs) {
        if (bytes <= 0) {
            continue;
        }
        const QString drive = FreeSpace::driveOf(path);
        const auto it = std::find_if(drives.begin(), drives.end(), [&drive](const auto &d) {
            return d.first.compare(drive, Qt::CaseInsensitive) == 0;
        });
        if (it != drives.end()) {
            it->second += bytes;
        } else {
            drives.append({drive, bytes});
            folderOf.insert(drive, path);
        }
    }
    QStringList lines;
    bool reserveCounted = false;
    for (const auto &[drive, bytes] : std::as_const(drives)) {
        const QString folder = folderOf.value(drive);
        qint64 free = FreeSpace::available(folder);
        // The database's drive keeps its reserve: the job stops there.
        const bool dbDrive = free >= 0 && FreeSpace::sameDrive(folder, Db::databasePath());
        if (dbDrive) {
            free = qMax<qint64>(free - FreeSpace::DbReserveBytes, 0);
        }
        if (free >= 0 && free < bytes) {
            lines << QCoreApplication::translate("MainWindow", "%1 — потрібно %2, вільно %3")
                         .arg(drive.isEmpty() ? QDir::toNativeSeparators(folder) : drive,
                              QLocale().formattedDataSize(bytes), QLocale().formattedDataSize(free));
            reserveCounted = reserveCounted || dbDrive;
        }
    }
    if (lines.isEmpty()) {
        return true;
    }
    QString text = QCoreApplication::translate("MainWindow", "Може не вистачити місця на диску:") + "\n" + lines.join('\n');
    if (reserveCounted) {
        text += "\n" + QCoreApplication::translate("MainWindow", "(на диску бази даних останні %1 лишаються для неї й "
                                                                 "тут не враховані)")
                           .arg(QLocale().formattedDataSize(FreeSpace::DbReserveBytes));
    }
    if (!note.isEmpty()) {
        text += "\n\n" + note;
    }
    text += "\n\n" + QCoreApplication::translate("MainWindow", "Почати все одно? Коли місце закінчиться, копіювання "
                                                               "зупиниться, а вже скопійоване залишиться.");
    return QMessageBox::warning(parent, title, text, QMessageBox::Yes | QMessageBox::No, QMessageBox::No)
           == QMessageBox::Yes;
}
