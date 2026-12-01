#ifndef ROOMCHECK_H
#define ROOMCHECK_H

#include <QList>
#include <QPair>
#include <QString>

class QWidget;

// Before a job copies `bytes` to each path (a folder; several on one drive are added up): if a drive has less room,
// asks whether to start anyway ("no" by default). True: start (also when the room is unknown). note: what may make
// the real need smaller, or empty.
bool confirmRoom(QWidget *parent, const QString &title, const QList<QPair<QString, qint64>> &needs,
                 const QString &note);

#endif // ROOMCHECK_H
