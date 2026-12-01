#include "scan/scanner.h"
#include "scan/scannerdetail.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QSet>

// Walking folders: real folders, links, every file once.

namespace Scanner {

using namespace detail;

QString fileSha256(const QString &path)
{
    return sha256Of(path);
}

bool isIgnoredFile(const QString &path)
{
    return isExcluded(path) || isJunkFile(path);
}

bool isRealFolder(const QFileInfo &info)
{
    return info.isDir() && !info.isSymLink() && !info.isJunction();
}

QStringList realSubfolders(const QString &folder)
{
    QStringList folders;
    const QFileInfoList entries = QDir(folder).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden,
                                                             QDir::Name | QDir::IgnoreCase);
    for (const QFileInfo &entry : entries) {
        if (isRealFolder(entry)) {
            folders << entry.fileName();
        }
    }
    return folders;
}

bool forEachFile(const QString &folder, bool followLinks,
                 const std::function<bool(const QString &path)> &onFile)
{
    return forEachFileInfo(folder, followLinks, [&onFile](const QFileInfo &info) { return onFile(info.filePath()); });
}

bool forEachFileInfo(const QString &folder, bool followLinks,
                     const std::function<bool(const QFileInfo &info)> &onFile)
{
    // Folder by folder: QDirIterator's own recursion skips symlinks but walks into junctions,
    // and knows nothing of loops.
    QSet<QString> walked; // folderIdentity of every folder walked
    QStringList pending{folder};
    QStringList links; // folder links: walked once nothing else is left
    for (;;) {
        QString dir;
        if (!pending.isEmpty()) {
            dir = pending.takeLast();
        } else if (!links.isEmpty()) {
            dir = links.takeFirst();
        } else {
            break;
        }
        const QString identity = folderIdentity(dir);
        if (walked.contains(identity)) {
            continue; // already walked through another path, or a loop back up
        }
        walked.insert(identity);

        QDirIterator it(dir, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Readable
                                 | QDir::Hidden | QDir::System);
        while (it.hasNext()) {
            it.next();
            const QFileInfo info = it.fileInfo();
            if (info.isDir()) {
                if (isRealFolder(info)) {
                    pending << info.absoluteFilePath();
                } else if (followLinks) {
                    links << info.absoluteFilePath();
                }
            } else if (!onFile(info)) {
                return false;
            }
        }
    }
    return true;
}

} // namespace Scanner
