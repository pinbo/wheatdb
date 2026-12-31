cmake_minimum_required(VERSION 3.21)
project(WheatDB VERSION 0.3.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Network Sql Widgets)
# QZipReader (used to open .xlsx) is private API: in QtCore since 6.6, QtGui before.
set(QT_NO_PRIVATE_MODULE_WARNING ON)
find_package(Qt6 QUIET OPTIONAL_COMPONENTS CorePrivate GuiPrivate)
qt_standard_project_setup()

# Everything except the GUI, shared by the application and the tests.
qt_add_library(wheatcore STATIC
    src/database.cpp src/database.h
    src/aiclient.cpp src/aiclient.h
    src/analysis.cpp src/trialdata.h
    src/assistant.cpp src/assistant.h
    src/breeding.cpp
    src/chartdata.cpp src/chartdata.h
    src/comparison.cpp src/comparison.h
    src/dataissues.cpp
    src/design.cpp src/design.h
    src/fieldbookapp.cpp src/fieldbookapp.h
    src/fieldmodel.cpp src/fieldmodel.h
    src/filter.cpp src/filter.h
    src/importcheck.cpp src/rowreader.h
    src/importundo.cpp
    src/keystore.cpp src/keystore.h
    src/labels.cpp src/labels.h
    src/linereport.cpp src/linereport.h
    src/lookup.cpp src/lookup.h src/lookupparts.h
    src/manualsql.cpp
    src/pedigree.cpp src/pedigree.h
    src/pictures.cpp src/pictures.h
    src/report.cpp src/report.h
    src/rrunner.cpp src/rrunner.h
    src/search.cpp src/search.h
    src/settings.cpp src/settings.h
    src/sql.cpp src/sql.h
    src/statistics.cpp src/statistics.h
    src/tablelookup.cpp
    src/tablereader.cpp src/tablereader.h
    src/trialimport.cpp src/trialimport.h
    src/userdata.cpp src/userdata.h
    src/usertable.cpp src/usertable.h
    src/usertables.cpp
    src/xlsreader.cpp src/xlsreader.h
)
target_include_directories(wheatcore PUBLIC src)
target_link_libraries(wheatcore
    PUBLIC Qt6::Core Qt6::Network Qt6::Sql
    PRIVATE Qt6::CorePrivate Qt6::GuiPrivate)

# To stop a long query, SQLite is called directly. That needs the library the Qt driver uses, which is the
# one of the system with the Qt of Homebrew. The Qt of qt.io has its own, and calling another library with its
# database would crash. There, only the reading of rows can be stopped.
if(APPLE)
    target_link_libraries(wheatcore PRIVATE "-framework Security")
    set(SQLITE_DRIVER "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_PLUGINS}/sqldrivers/libqsqlite.dylib")
    set(SQLITE_DRIVER_LIBRARIES "")
    if(EXISTS "${SQLITE_DRIVER}")
        execute_process(COMMAND otool -L "${SQLITE_DRIVER}" OUTPUT_VARIABLE SQLITE_DRIVER_LIBRARIES)
    endif()
    if(SQLITE_DRIVER_LIBRARIES MATCHES "/usr/lib/libsqlite3")
        target_link_libraries(wheatcore PRIVATE sqlite3)
        target_compile_definitions(wheatcore PUBLIC HAVE_SYSTEM_SQLITE)
        message(STATUS "Long SQL commands can be stopped")
    endif()
elseif(WIN32)
    target_link_libraries(wheatcore PRIVATE advapi32)
endif()

# The first version of the database, and the upgrades applied on top of it, in order.
qt_add_resources(wheatcore "assets" PREFIX "/" FILES schema.sql)
qt_add_resources(wheatcore "migrations" PREFIX "/" FILES migrations/001.sql migrations/002.sql migrations/003.sql
    migrations/004.sql migrations/005.sql)

file(GLOB R_SCRIPTS RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS r/*.R)
qt_add_resources(wheatcore "scripts" PREFIX "/" FILES ${R_SCRIPTS})

qt_add_executable(WheatDB
    src/main.cpp
    src/aichooser.cpp src/aichooser.h
    src/aisettings.cpp src/aisettings.h
    src/askpanel.cpp src/askpanel.h
    src/assistantpage.cpp src/assistantpage.h
    src/chartpanel.cpp src/chartpanel.h
    src/chartspage.cpp src/chartspage.h
    src/chartview.cpp src/chartview.h
    src/columnimport.cpp src/columnimport.h
    src/newtraits.cpp src/newtraits.h
    src/problemsdialog.cpp src/problemsdialog.h
    src/comparepage.cpp src/comparepage.h
    src/dataanalysis.cpp src/dataanalysis.h
    src/datacharts.cpp src/datacharts.h
    src/datacheckpage.cpp src/datacheckpage.h
    src/datachooser.cpp src/datachooser.h
    src/dialogs.cpp src/dialogs.h
    src/importdialog.cpp src/importdialog.h
    src/labeldialog.cpp src/labeldialog.h
    src/mainwindow.cpp src/mainwindow.h
    src/pages.cpp src/pages.h
    src/pedigreepage.cpp src/pedigreepage.h
    src/picturedialogs.cpp src/picturedialogs.h
    src/fieldbookdialog.cpp src/fieldbookdialog.h
    src/fieldmap.cpp src/fieldmap.h
    src/lineprofile.cpp src/lineprofile.h
    src/rpage.cpp src/rpage.h
    src/conditionlist.cpp src/conditionlist.h
    src/searchpage.cpp src/searchpage.h
    src/tablesearchpage.cpp src/tablesearchpage.h
    src/sqlpage.cpp src/sqlpage.h
    src/tabledialogs.cpp src/tabledialogs.h
    src/tablespage.cpp src/tablespage.h
    src/trialchooser.cpp src/trialchooser.h
    src/trialpages.cpp src/trialpages.h
    src/widgets.cpp src/widgets.h
    icon/wheatdb.icns
)
if(WIN32)
    target_sources(WheatDB PRIVATE icon/wheatdb.rc)
endif()
set_source_files_properties(icon/wheatdb.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
qt_add_resources(WheatDB "icon" PREFIX "/" FILES icon/wheatdb.png)
target_link_libraries(WheatDB PRIVATE wheatcore Qt6::Widgets)
set_target_properties(WheatDB PROPERTIES
    MACOSX_BUNDLE ON
    MACOSX_BUNDLE_BUNDLE_NAME "WheatDB"
    MACOSX_BUNDLE_ICON_FILE "wheatdb.icns"
    MACOSX_BUNDLE_GUI_IDENTIFIER "org.wheatdb.app"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    WIN32_EXECUTABLE ON
)

include(GNUInstallDirs)
install(TARGETS WheatDB
    BUNDLE DESTINATION .
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
if(WIN32) # the libraries of the compiler as files beside the program, instead of an installer
    set(DEPLOY_OPTIONS NO_COMPILER_RUNTIME)
    set(CMAKE_INSTALL_SYSTEM_RUNTIME_DESTINATION ${CMAKE_INSTALL_BINDIR})
    include(InstallRequiredSystemLibraries)
endif()
qt_generate_deploy_app_script(TARGET WheatDB
    OUTPUT_SCRIPT deploy_script
    NO_UNSUPPORTED_PLATFORM_ERROR
    ${DEPLOY_OPTIONS})
install(SCRIPT ${deploy_script})
if(APPLE)
    install(CODE "execute_process(COMMAND \"${CMAKE_COMMAND}\" \"-DAPP=\$ENV{DESTDIR}\${CMAKE_INSTALL_PREFIX}/WheatDB.app\"
        -P \"${CMAKE_CURRENT_SOURCE_DIR}/cmake/trim_bundle.cmake\" COMMAND_ERROR_IS_FATAL ANY)")
elseif(WIN32) # WheatDB does not use Mimer databases
    install(CODE "file(REMOVE \"\${QT_DEPLOY_PREFIX}/\${QT_DEPLOY_PLUGINS_DIR}/sqldrivers/qsqlmimer.dll\")")
endif()

include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    qt_add_executable(test_core tests/test_core.cpp)
    set_target_properties(test_core PROPERTIES MACOSX_BUNDLE OFF)
    target_compile_definitions(test_core PRIVATE SCHEMA_FILE="${CMAKE_CURRENT_SOURCE_DIR}/schema.sql"
        TEST_DATA="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
    target_link_libraries(test_core PRIVATE wheatcore Qt6::Gui Qt6::Test)
    add_test(NAME core COMMAND test_core)
    qt_add_executable(test_table tests/test_table.cpp src/widgets.cpp src/widgets.h src/fieldmap.cpp src/fieldmap.h)
    set_target_properties(test_table PROPERTIES MACOSX_BUNDLE OFF)
    target_link_libraries(test_table PRIVATE wheatcore Qt6::Widgets Qt6::Test)
    if(WIN32)
        add_test(NAME table COMMAND test_table)
    else()
        add_test(NAME table COMMAND test_table -platform offscreen)
    endif()
endif()
