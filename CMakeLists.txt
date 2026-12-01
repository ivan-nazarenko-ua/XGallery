cmake_minimum_required(VERSION 3.16)

project(XGallery VERSION 1.4.0 LANGUAGES CXX)

set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets Sql Concurrent Network)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets Sql Concurrent Network LinguistTools)

set(PROJECT_SOURCES
        src/main.cpp

        src/app/i18n.h
        src/app/i18n.cpp
        src/app/languagedialog.h
        src/app/languagedialog.cpp

        src/core/collections.h
        src/core/collections.cpp
        src/core/freespace.h
        src/core/freespace.cpp
        src/core/imagerotation.h
        src/core/imagerotation.cpp
        src/core/mediafiles.h
        src/core/mediafiles.cpp
        src/core/textorder.h
        src/core/thumbcache.h
        src/core/thumbcache.cpp
        src/core/virtualpath.h
        src/core/virtualpath.cpp

        src/db/collectionqueries.cpp
        src/db/connection.cpp
        src/db/database.h
        src/db/detail.h
        src/db/detail.cpp
        src/db/duplicates.cpp
        src/db/galleries.cpp
        src/db/images.cpp
        src/db/migrations.h
        src/db/migrations.cpp
        src/db/migrationsql.h
        src/db/migrationsql.cpp
        src/db/migrationsteps.h
        src/db/migrationsteps1.cpp
        src/db/migrationsteps2.cpp
        src/db/profilestore.cpp
        src/db/search.cpp
        src/db/taggroups.cpp
        src/db/tags.cpp

        src/download/downloaddialog.h
        src/download/downloaddialog.cpp
        src/download/downloaddialog_import.cpp
        src/download/downloaddialog_profiles.cpp
        src/download/downloaddialog_run.cpp
        src/download/downloaddialog_tags.cpp
        src/download/downloadnames.h
        src/download/downloadnames.cpp
        src/download/downloadprofile.h
        src/download/downloadprofile.cpp
        src/download/htmllinks.h
        src/download/htmllinks.cpp
        src/download/httpfetcher.h
        src/download/httpfetcher.cpp

        src/scan/folderwalk.cpp
        src/scan/import.cpp
        src/scan/junk.cpp
        src/scan/names.cpp
        src/scan/records.cpp
        src/scan/recycle.cpp
        src/scan/recyclesink.h
        src/scan/rescan.cpp
        src/scan/scanner.h
        src/scan/scannerdetail.h
        src/scan/scannerdetail.cpp
        src/scan/tagwriter.h
        src/scan/tagwriter.cpp

        src/sync/apply.cpp
        src/sync/compare.cpp
        src/sync/comscope.h
        src/sync/fileops.h
        src/sync/fileops.cpp
        src/sync/folders.h
        src/sync/folders.cpp
        src/sync/foldersync.h
        src/sync/gallerywriter.h
        src/sync/gallerywriter.cpp
        src/sync/plan.h
        src/sync/progress.h
        src/sync/syncdetail.h
        src/sync/syncdetail.cpp

        src/ui/busydialog.h
        src/ui/busydialog.cpp
        src/ui/collectiondialog.h
        src/ui/collectiondialog.cpp
        src/ui/duplicatesdialog.h
        src/ui/duplicatesdialog.cpp
        src/ui/gallerydialog.h
        src/ui/gallerydialog.cpp
        src/ui/imagemetadialog.h
        src/ui/imagemetadialog.cpp
        src/ui/imagemetadialog_tags.cpp
        src/ui/imageviewer.h
        src/ui/imageviewer.cpp
        src/ui/tagpickerdialog.h
        src/ui/tagpickerdialog.cpp
        src/ui/tagpickerdialog_entries.cpp
        src/ui/trashprompt.h
        src/ui/trashprompt.cpp

        src/ui/mainwindow/mainwindow.h
        src/ui/mainwindow/mainwindow.cpp
        src/ui/mainwindow/mainwindow.ui
        src/ui/mainwindow/mainwindow_collections.cpp
        src/ui/mainwindow/mainwindow_files.cpp
        src/ui/mainwindow/mainwindow_foldersync.cpp
        src/ui/mainwindow/mainwindow_galleries.cpp
        src/ui/mainwindow/mainwindow_grid.cpp
        src/ui/mainwindow/mainwindow_hiddentags.cpp
        src/ui/mainwindow/mainwindow_import.cpp
        src/ui/mainwindow/mainwindow_search.cpp
        src/ui/mainwindow/mainwindow_selection.cpp
        src/ui/mainwindow/mainwindow_tagedit.cpp
        src/ui/mainwindow/mainwindow_taglist.cpp
        src/ui/mainwindow/mainwindow_tools.cpp
        src/ui/mainwindow/mainwindow_ui.cpp
        src/ui/mainwindow/roomcheck.h
        src/ui/mainwindow/roomcheck.cpp
        src/ui/mainwindow/settingskeys.h

        src/ui/widgets/busyspinner.h
        src/ui/widgets/busyspinner.cpp
        src/ui/widgets/wrappedtext.h
        src/ui/widgets/wrappedtext.cpp
        src/ui/widgets/wrappingcheckbox.h
        src/ui/widgets/wrappingcheckbox.cpp
        src/ui/widgets/wrappingitemdelegate.h
        src/ui/widgets/wrappingitemdelegate.cpp
        src/ui/widgets/wrappinglabel.h
        src/ui/widgets/wrappinglabel.cpp

        resources.qrc
        third_party/xxhash/xxhash.h
)

if(${QT_VERSION_MAJOR} GREATER_EQUAL 6)
    qt_add_executable(XGallery
        MANUAL_FINALIZATION
        ${PROJECT_SOURCES}
    )
# Define target properties for Android with Qt 6 as:
#    set_property(TARGET XGallery APPEND PROPERTY QT_ANDROID_PACKAGE_SOURCE_DIR
#                 ${CMAKE_CURRENT_SOURCE_DIR}/android)
# For more information, see https://doc.qt.io/qt-6/qt-add-executable.html#target-creation
else()
    if(ANDROID)
        add_library(XGallery SHARED
            ${PROJECT_SOURCES}
        )
# Define properties for Android with Qt 5 after find_package() calls as:
#    set(ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/android")
    else()
        add_executable(XGallery
            ${PROJECT_SOURCES}
        )
    endif()
endif()

# Includes are spelled from src/ ("db/database.h"); vendored code is a system include (no warnings).
target_include_directories(XGallery PRIVATE src)
target_include_directories(XGallery SYSTEM PRIVATE third_party)

# Strict warnings for our own code; the build must stay free of them.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(XGallery PRIVATE
        -Wall -Wextra -Wpedantic -Wshadow -Wold-style-cast -Wnon-virtual-dtor -Woverloaded-virtual
        -Wcast-qual -Wimplicit-fallthrough -Wmissing-declarations)
endif()

target_link_libraries(XGallery PRIVATE
    Qt${QT_VERSION_MAJOR}::Widgets
    Qt${QT_VERSION_MAJOR}::Sql
    Qt${QT_VERSION_MAJOR}::Concurrent
    Qt${QT_VERSION_MAJOR}::Network
)

if(WIN32)
    # Program icon for the .exe (Explorer, taskbar)
    target_sources(XGallery PRIVATE xgallery.rc)
    # windres doesn't track the .ico it embeds
    set_source_files_properties(xgallery.rc PROPERTIES OBJECT_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/xgallery.ico)
    # Explorer thumbnails for videos (mediafiles.cpp)
    target_link_libraries(XGallery PRIVATE ole32 shell32 uuid)
endif()

# Qt for iOS sets MACOSX_BUNDLE_GUI_IDENTIFIER automatically since Qt 6.1.
# If you are developing for iOS or macOS you should consider setting an
# explicit, fixed bundle identifier manually though.
if(${QT_VERSION} VERSION_LESS 6.1.0)
  set(BUNDLE_ID_OPTION MACOSX_BUNDLE_GUI_IDENTIFIER com.example.XGallery)
endif()
set_target_properties(XGallery PROPERTIES
    ${BUNDLE_ID_OPTION}
    MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
    MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}
    MACOSX_BUNDLE TRUE
    WIN32_EXECUTABLE TRUE
)

include(GNUInstallDirs)
install(TARGETS XGallery
    BUNDLE DESTINATION .
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)

# UI translations (source strings are Ukrainian). Update the .ts files with lupdate, then fill in
# the translations; the .qm files are built and embedded under :/i18n automatically.
qt_add_translations(XGallery
    TS_FILES translations/xgallery_en.ts translations/xgallery_fr.ts
    RESOURCE_PREFIX /i18n
)

if(QT_VERSION_MAJOR EQUAL 6)
    qt_finalize_executable(XGallery)
endif()

# Files that are part of the project but not built: listed only so that IDEs (Qt Creator) show them.
add_custom_target(XGalleryOtherFiles SOURCES
    .gitignore
    .clang-tidy
    CLAUDE.md
    README.md
    README.uk.md
    README.fr.md
    LICENSE
    licenses/lgpl-3.0.txt
    licenses/gpl-3.0.txt
    licenses/GCC-exception-3.1.txt
    licenses/winpthreads-COPYING.txt
    licenses/MIT.txt
    licenses/INSTALLER-LICENSE.txt
    licenses/INSTALLER-LICENSE.uk.txt
    licenses/INSTALLER-LICENSE.fr.txt
    licenses/THIRD-PARTY-NOTICES.txt
    licenses/xxHash-BSD-2-Clause.txt
    BUILD.md
    BUILD.uk.md
    BUILD.fr.md
    xgallery.iss
    tools/gen_third_party_notices.py
    third_party/xxhash/LICENSE
    logo.svg
    flags/ua.svg
    flags/us.svg
    flags/fr.svg
)
