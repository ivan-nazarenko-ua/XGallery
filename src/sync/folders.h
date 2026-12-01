#ifndef FOLDERS_H
#define FOLDERS_H

#include <QDir>
#include <QHash>
#include <QString>

#include <optional>

namespace FolderSync::detail {

// Folders of the target as they are spelled on disk ("море" finds an existing "Море"), created when missing.
class Folders
{
public:
    explicit Folders(const QString &root) : m_root(root) {}

    // The relative folder's real spelling; nullopt if it can't be created.
    std::optional<QString> make(const QString &relative);

private:
    QDir m_root;
    QHash<QString, QString> m_known; // pathKey(relative as asked) -> real relative path
};

} // namespace FolderSync::detail

#endif // FOLDERS_H
