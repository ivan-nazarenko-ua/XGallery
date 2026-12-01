#include "scan/scanner.h"
#include "scan/scannerdetail.h"

#include <QRegularExpression>

// File and folder names: what Windows accepts, the tags folders give.

namespace Scanner {

using namespace detail;

bool isValidFolderName(const QString &name)
{
    static const QRegularExpression forbidden(QStringLiteral(R"([\\/:*?"<>|])"));
    return !name.isEmpty() && name != "." && name != ".." && !name.contains(forbidden) && !name.endsWith('.');
}

QStringList folderTags(const QString &relativePath)
{
    return tagsFromRelativePath(relativePath);
}

bool isValidFileName(const QString &name)
{
    static const QRegularExpression forbidden(QStringLiteral(R"([\\/:*?"<>|\x00-\x1f])"));
    return !name.isEmpty() && !name.contains(forbidden) && !name.endsWith('.') && !name.endsWith(' ')
           && !isReservedName(name);
}

} // namespace Scanner
