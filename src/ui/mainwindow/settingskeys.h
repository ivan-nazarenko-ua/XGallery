#ifndef SETTINGSKEYS_H
#define SETTINGSKEYS_H

// Keys of the settings the main window keeps in the DB (Db::setting, Db::gallerySetting).
namespace SettingsKeys {

inline constexpr const char *CurrentGallery = "current_gallery";
inline constexpr const char *SortOrder = "sort_order";
inline constexpr const char *KeepExtension = "keep_extension_on_rename"; // "0" = off; not set = on
inline constexpr const char *FollowFolderLinks = "follow_folder_links";  // "1" = on; not set = off
inline constexpr const char *ImportRootFolder = "import_root_folder";    // per gallery: the folder last chosen for an import

} // namespace SettingsKeys

#endif // SETTINGSKEYS_H
