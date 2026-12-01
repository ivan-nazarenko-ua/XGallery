#include "sync/folders.h"

#include "sync/syncdetail.h"

namespace FolderSync::detail {

std::optional<QString> Folders::make(const QString &relative)
{
    QString current;
    for (const QString &segment : relative.split('/', Qt::SkipEmptyParts)) {
        const QString wanted = joined(current, segment);
        const auto cached = m_known.constFind(pathKey(wanted));
        if (cached != m_known.constEnd()) {
            current = *cached;
            continue;
        }
        const QDir parent(m_root.filePath(current.isEmpty() ? "." : current));
        QString real;
        for (const QString &name :
             parent.entryList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System)) {
            if (name.compare(segment, Qt::CaseInsensitive) == 0) {
                real = name;
                break;
            }
        }
        if (real.isEmpty()) {
            if (!parent.mkdir(segment)) {
                return std::nullopt;
            }
            real = segment;
        }
        m_known.insert(pathKey(wanted), joined(current, real));
        current = joined(current, real);
    }
    return current;
}

} // namespace FolderSync::detail
