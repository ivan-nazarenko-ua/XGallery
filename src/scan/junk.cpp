#include "scan/scanner.h"
#include "scan/scannerdetail.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSet>

// "Видалити сміття" (Delete junk): Thumbs.db, desktop.ini and empty folders.

namespace Scanner {

using namespace detail;

bool isJunkFile(const QString &path)
{
    static const QStringList names = {"thumbs.db", "desktop.ini"};
    return names.contains(QFileInfo(path).fileName(), Qt::CaseInsensitive);
}

JunkScan findJunk(const QString &rootFolder)
{
    const QString root = QDir::cleanPath(rootFolder);
    JunkScan result;
    QStringList dirs;
    QSet<QString> notEmpty; // folders known to hold something that stays

    // Folder by folder: QDirIterator's own recursion skips symlinks but walks into junctions,
    // i.e. into folders outside the gallery. A folder mounted inside itself (Linux bind mount) is
    // not a link: it is walked once.
    QSet<QString> walked;
    QStringList pending{root};
    while (!pending.isEmpty()) {
        const QString dir = pending.takeLast();
        const QString identity = folderIdentity(dir);
        if (walked.contains(identity)) {
            notEmpty.insert(dir); // never "empty": the mount point stays (and keeps its parent), like a link
            continue;
        }
        walked.insert(identity);
        QDirIterator it(dir, QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System);
        while (it.hasNext()) {
            it.next();
            const QFileInfo fi = it.fileInfo();
            if (isInProgramFolder(fi.absoluteFilePath())) {
                notEmpty.insert(fi.absolutePath()); // the program's folder is never touched and keeps its parent
                continue;
            }
            if (isRealFolder(fi)) {
                dirs << fi.absoluteFilePath();
                pending << fi.absoluteFilePath();
            } else if (fi.isFile() && !fi.isSymLink() && isJunkFile(fi.fileName())) {
                result.junkFiles << fi.absoluteFilePath(); // goes away, doesn't keep the folder
            } else {
                notEmpty.insert(fi.absolutePath()); // a real file (or link) keeps its folder alive
            }
        }
    }

    // Deepest first: a folder is empty if nothing marked it and none of its subfolders stays.
    std::sort(dirs.begin(), dirs.end(), [](const QString &a, const QString &b) {
        return a.count('/') > b.count('/');
    });
    for (const QString &dir : std::as_const(dirs)) {
        if (notEmpty.contains(dir)) {
            notEmpty.insert(QFileInfo(dir).absolutePath());
        } else {
            result.emptyFolders << dir;
        }
    }
    return result;
}

JunkRemoval removeJunk(const JunkScan &junk)
{
    JunkRemoval result;
    // Junk files first; failures are silently skipped (they are often locked by Explorer).
    QStringList keptJunk;
    for (const QString &file : junk.junkFiles) {
        QFile::setPermissions(file, QFile::permissions(file) | QFile::WriteOwner | QFile::WriteUser);
        if (QFile::remove(file)) {
            ++result.removedFiles;
        } else {
            keptJunk << file;
        }
    }

    // Then folders, deepest first, so a parent is already empty when its turn comes.
    for (const QString &folder : junk.emptyFolders) {
        if (QDir().rmdir(folder)) {
            ++result.removedFolders;
            continue;
        }
        // A junk file we couldn't delete keeps its folders: that's expected, not an error.
        const bool explained = std::any_of(keptJunk.cbegin(), keptJunk.cend(), [&folder](const QString &f) {
            return f.startsWith(folder + '/', Qt::CaseInsensitive);
        });
        if (!explained) {
            result.failedFolders << QDir::toNativeSeparators(folder);
        }
    }
    return result;
}

} // namespace Scanner
