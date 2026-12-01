#include "sync/fileops.h"

#include "sync/progress.h"
#include "sync/syncdetail.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTimeZone>

namespace FolderSync::detail {

Removal removeFile(const QString &path, const Scanner::TrashQuestion &ask, bool *allPermanently, QString *error)
{
    if (!QFileInfo::exists(path)) {
        return Removal::Gone;
    }
    Scanner::RecycleOutcome outcome = Scanner::recycleFile(path, error);
    if (outcome == Scanner::RecycleOutcome::NotRecyclable) {
        const Scanner::TrashChoice choice = *allPermanently
                                                ? Scanner::TrashChoice::DeleteAllPermanently
                                                : ask(path, Scanner::TrashProblem::NotRecyclable, QString());
        if (choice == Scanner::TrashChoice::DeleteAllPermanently) {
            *allPermanently = true;
        }
        if (choice != Scanner::TrashChoice::DeletePermanently && choice != Scanner::TrashChoice::DeleteAllPermanently) {
            return Removal::Stop;
        }
        QFile file(path);
        if (file.remove()) {
            return Removal::DeletedPermanently;
        }
        outcome = Scanner::RecycleOutcome::Failed;
        *error = file.errorString();
    }
    if (outcome == Scanner::RecycleOutcome::Failed) {
        return ask(path, Scanner::TrashProblem::Failed, *error) == Scanner::TrashChoice::Continue ? Removal::Left
                                                                                                   : Removal::Stop;
    }
    return Removal::Gone;
}

CopyOutcome copyToPart(const QString &source, const QString &part, Progress &progress, Control *control,
                       const QString &text, QString *sha256, QString *error)
{
    QFile in(source);
    if (!in.open(QIODevice::ReadOnly)) {
        *error = in.errorString();
        return CopyOutcome::Failed;
    }
    QFile out(part);
    if (!out.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        *error = out.errorString();
        return CopyOutcome::Failed;
    }
    const auto discard = [&out] {
        out.close();
        out.remove();
    };
    QCryptographicHash hash(QCryptographicHash::Sha256);
    const qint64 size = in.size();
    QByteArray buffer(ChunkSize, Qt::Uninitialized);
    qint64 copied = 0;
    for (;;) {
        if (stopRequested(control)) {
            discard();
            return CopyOutcome::Stopped;
        }
        const qint64 n = in.read(buffer.data(), ChunkSize);
        if (n < 0) {
            *error = in.errorString();
            discard();
            return CopyOutcome::Failed;
        }
        if (n == 0) {
            break;
        }
        if (out.write(buffer.constData(), n) != n) {
            *error = out.errorString();
            discard();
            return CopyOutcome::Failed;
        }
        if (sha256) {
            hash.addData(QByteArrayView(buffer.constData(), n));
        }
        copied += n;
        progress.add(n);
        progress.show(withPercent(text, copied, size));
    }
    // Flushed first: a later write would set the time again.
    if (!out.flush()) {
        *error = out.errorString();
        discard();
        return CopyOutcome::Failed;
    }
    out.setFileTime(QFileInfo(source).lastModified(QTimeZone::UTC), QFileDevice::FileModificationTime);
    out.close();
    if (out.error() != QFileDevice::NoError) {
        *error = out.errorString();
        out.remove();
        return CopyOutcome::Failed;
    }
    if (sha256) {
        *sha256 = QString::fromLatin1(hash.result().toHex());
    }
    return CopyOutcome::Done;
}

QString freeName(const QDir &dir, const QString &name, const QString &suffix)
{
    QString candidate = name + suffix;
    for (int n = 1; dir.exists(candidate); ++n) {
        candidate = name + suffix + QString::number(n);
    }
    return candidate;
}

qint64 mtimeOf(const QString &path)
{
    return QFileInfo(path).lastModified(QTimeZone::UTC).toMSecsSinceEpoch();
}

QString numberedName(const QDir &dir, const QString &fileName)
{
    if (!dir.exists(fileName)) {
        return fileName;
    }
    const QFileInfo info(fileName);
    const QString base = info.completeBaseName();
    const QString suffix = info.suffix().isEmpty() ? QString() : '.' + info.suffix();
    for (int n = 1;; ++n) {
        // One arg() call: chained ones would treat a "%1" in the file name as a placeholder.
        const QString candidate = QStringLiteral("%1 (%2)%3").arg(base, QString::number(n), suffix);
        if (!dir.exists(candidate)) {
            return candidate;
        }
    }
}

} // namespace FolderSync::detail
