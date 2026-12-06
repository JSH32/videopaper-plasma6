cmake_minimum_required(VERSION 3.24)
project(videopaper-plasma6 VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(QT_MAJOR_VERSION 6)

find_package(ECM REQUIRED NO_MODULE)
list(APPEND CMAKE_MODULE_PATH ${ECM_MODULE_PATH})

include(KDEInstallDirs6)
include(KDECMakeSettings)
include(KDECompilerSettings NO_POLICY_SCOPE)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Quick Qml)
find_package(PkgConfig REQUIRED)

if(COMMAND qt_policy)
    qt_policy(SET QTP0001 NEW)
endif()

pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET
    libavcodec
    libavformat
    libavutil
    libswscale
)

set(QML_MODULE_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/org/videopaper/plasma6/private")

qt_add_qml_module(videopaperplugin
    URI org.videopaper.plasma6.private
    VERSION 1.0
    PLUGIN_TARGET videopaperplugin
    OUTPUT_DIRECTORY "${QML_MODULE_OUTPUT_DIR}"
    SOURCES
        src/videowallpaperitem.h
        src/videowallpaperitem.cpp
)

set_target_properties(videopaperplugin PROPERTIES PREFIX "lib")

target_include_directories(videopaperplugin PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
)

target_link_libraries(videopaperplugin PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Quick
    Qt6::Qml
    PkgConfig::FFMPEG
)

set(QML_INSTALL_DIR "${KDE_INSTALL_QMLDIR}/org/videopaper/plasma6/private")
install(TARGETS videopaperplugin
    DESTINATION "${QML_INSTALL_DIR}"
)
install(FILES
    "${QML_MODULE_OUTPUT_DIR}/qmldir"
    "${QML_MODULE_OUTPUT_DIR}/videopaperplugin.qmltypes"
    DESTINATION "${QML_INSTALL_DIR}"
)

install(DIRECTORY package/
    DESTINATION "${KDE_INSTALL_DATADIR}/plasma/wallpapers/org.videopaper.plasma6"
)

set(CPACK_PACKAGE_NAME "videopaper-plasma6")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_CONTACT "https://github.com/JSH32/videopaper-plasma6")
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/JSH32/videopaper-plasma6")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Lightweight video wallpaper plugin for KDE Plasma 6")
set(CPACK_RPM_PACKAGE_LICENSE "MIT")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
include(CPack)
