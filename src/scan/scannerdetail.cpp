#include "scan/scannerdetail.h"

#include "core/thumbcache.h"
#include "db/database.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <sys/stat.h>
#endif

namespace Scanner::detail {

QString folderIdentity(const QString &path)
{
#ifdef Q_OS_WIN
    // No access rights needed for the file index; BACKUP_SEMANTICS opens directories.
    const HANDLE handle = CreateFileW(reinterpret_cast<const wchar_t *>(QDir::toNativeSeparators(path).utf16()), 0,
                                      FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                      OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, nullptr);
    if (handle != INVALID_HANDLE_VALUE) {
        BY_HANDLE_FILE_INFORMATION info;
        const bool ok = GetFileInformationByHandle(handle, &info);
        CloseHandle(handle);
        if (ok) {
            return QStringLiteral("%1:%2:%3")
                .arg(quint32(info.dwVolumeSerialNumber))
                .arg(quint32(info.nFileIndexHigh))
                .arg(quint32(info.nFileIndexLow));
        }
    }
#else
    struct stat st;
    if (::stat(QFile::encodeName(path).constData(), &st) == 0) {
        return QStringLiteral("%1:%2").arg(quint64(st.st_dev)).arg(quint64(st.st_ino));
    }
#endif
    // Not readable that way: the resolved path still catches links.
    const QString canonical = QFileInfo(path).canonicalFilePath();
    return canonical.isEmpty() ? QDir::cleanPath(path) : canonical;
}

QString contentKey(const QString &sha256, qint64 size)
{
    return sha256 + ':' + QString::number(size);
}

QString sha256Of(const QString &path)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return {};
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&f)) {
        return {};
    }
    return QString::fromLatin1(hash.result().toHex());
}

bool isInProgramFolder(const QString &path)
{
    static const QString programDir = QDir::cleanPath(QCoreApplication::applicationDirPath());
    const QString p = QDir::cleanPath(path);
    return p.compare(programDir, Qt::CaseInsensitive) == 0
           || p.startsWith(programDir + '/', Qt::CaseInsensitive);
}

bool isExcluded(const QString &path)
{
    static const QStringList suffixes = {"db", "ini"};
    if (suffixes.contains(QFileInfo(path).suffix(), Qt::CaseInsensitive)) {
        return true;
    }
    if (QDir::isRelativePath(path)) {
        return false;
    }
    if (isInProgramFolder(path)) {
        return true;
    }
    static const QString dbPath = QFileInfo(Db::databasePath()).absoluteFilePath();
    static const QString thumbsDir = QDir::cleanPath(QFileInfo(ThumbCache::folder()).absoluteFilePath());
    const QString absolute = QFileInfo(path).absoluteFilePath();
    for (const char *side : {"", "-journal", "-wal", "-shm"}) {
        if (absolute.compare(dbPath + QLatin1String(side), Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return absolute.startsWith(thumbsDir + '/', Qt::CaseInsensitive);
}

bool isReservedName(const QString &name)
{
    static const QStringList reserved = {
        "CON", "PRN", "AUX", "NUL",
        "COM0", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
        "COM¹", "COM²", "COM³",
        "LPT0", "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9",
        "LPT¹", "LPT²", "LPT³"};
    return reserved.contains(name.section('.', 0, 0).trimmed().toUpper());
}

QString safeFolderName(const QString &name)
{
    if (!isReservedName(name)) {
        return name;
    }
    const qsizetype dot = name.indexOf('.');
    return dot < 0 ? name + '_' : name.left(dot) + '_' + name.mid(dot);
}

QString folderTagName(const QString &folder)
{
    const qsizetype dot = folder.indexOf('.');
    const QString stem = dot < 0 ? folder : folder.left(dot);
    if (stem.endsWith('_')) {
        const QString original = stem.chopped(1) + (dot < 0 ? QString() : folder.mid(dot));
        if (isReservedName(original)) {
            return original;
        }
    }
    return folder;
}

QStringList tagsFromRelativePath(const QString &relativePath)
{
    QStringList parts = relativePath.split('/', Qt::SkipEmptyParts);
    if (!parts.isEmpty()) {
        parts.removeLast(); // the file name itself
    }
    QStringList tags;
    for (const QString &folder : std::as_const(parts)) {
        const QString tag = Db::normalizeTag(folderTagName(folder).replace(',', ' '));
        if (!tag.isEmpty() && !tags.contains(tag)) {
            tags << tag;
        }
    }
    return tags;
}

QString freeFileName(const QDir &dir, const QString &fileName)
{
    if (!dir.exists(fileName)) {
        return fileName;
    }
    const QFileInfo fi(fileName);
    const QString base = fi.completeBaseName();
    const QString suffix = fi.suffix().isEmpty() ? QString() : '.' + fi.suffix();
    for (int n = 1;; ++n) {
        // One arg() call: chained ones would treat a "%1"/"%2B" in the file name as a placeholder.
        const QString candidate = QString("%1 (%2)%3").arg(base, QString::number(n), suffix);
        if (!dir.exists(candidate)) {
            return candidate;
        }
    }
}

} // namespace Scanner::detail
