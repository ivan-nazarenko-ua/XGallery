#ifndef PLAN_H
#define PLAN_H

#include <QList>
#include <QString>

namespace FolderSync::detail {

// What one direction of a sync does, in this order: deletes, moves, copies.

struct DeleteStep
{
    QString path; // relative to the target root
    qint64 imageId = 0;
    QString sha256 = {};
};

struct MoveStep
{
    QString from; // relative to the target root
    QString to;
    qint64 imageId = 0;
};

struct CopyStep
{
    QString source; // relative to the source root
    QString target; // relative to the target root
    qint64 size = 0;
    bool replace = false; // the target has an old version, deleted once the copy is ready
    qint64 imageId = 0;   // replace in the gallery: the record
    QString oldSha256 = {};
    bool numberOnClash = false; // the name is taken: "name (1).ext" (merge)
};

struct Plan
{
    QString sourceRoot;
    QString targetRoot;
    QList<DeleteStep> deletes;
    QList<MoveStep> moves;
    QList<CopyStep> copies;
};

} // namespace FolderSync::detail

#endif // PLAN_H
