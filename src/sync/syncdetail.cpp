#include "sync/syncdetail.h"

#include "sync/progress.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QThread>

namespace FolderSync::detail {

QString tr(const char *text)
{
    return QCoreApplication::translate("FolderSync", text);
}

QString pathKey(const QString &path)
{
    return path.toCaseFolded();
}

QString contentKey(const QString &sha256, qint64 size)
{
    return sha256 + ':' + QString::number(size);
}

QString parentOf(const QString &relative)
{
    const qsizetype slash = relative.lastIndexOf('/');
    return slash < 0 ? QString() : relative.left(slash);
}

QString nameOf(const QString &relative)
{
    return relative.mid(relative.lastIndexOf('/') + 1);
}

QString joined(const QString &dir, const QString &name)
{
    return dir.isEmpty() ? name : dir + '/' + name;
}

QString shown(const QString &relative)
{
    return QDir::toNativeSeparators(relative);
}

bool stopRequested(Control *control)
{
    while (control->pause && !control->stop) {
        QThread::msleep(50);
    }
    return control->stop;
}

QString withPercent(const QString &text, qint64 done, qint64 size)
{
    return size >= PercentFrom ? text + QStringLiteral(" (%1 %)").arg(done * 100 / std::max<qint64>(size, 1)) : text;
}

QString hashFile(const QString &path, Progress &progress, Control *control, const QString &text, bool *stopped)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    const qint64 size = file.size();
    QByteArray buffer(ChunkSize, Qt::Uninitialized);
    qint64 read = 0;
    for (;;) {
        if (stopRequested(control)) {
            *stopped = true;
            return {};
        }
        const qint64 n = file.read(buffer.data(), ChunkSize);
        if (n < 0) {
            return {};
        }
        if (n == 0) {
            break;
        }
        hash.addData(QByteArrayView(buffer.constData(), n));
        read += n;
        progress.add(n);
        progress.show(withPercent(text, read, size));
    }
    return QString::fromLatin1(hash.result().toHex());
}

bool isOwnTemporary(const QString &path)
{
    return path.endsWith(PartSuffix, Qt::CaseInsensitive) || path.contains(AsideSuffix, Qt::CaseInsensitive);
}

} // namespace FolderSync::detail
