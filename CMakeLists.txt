cmake_minimum_required(VERSION 3.24)
project(videopaper-plasma6 VERSION 0.2.0 LANGUAGES CXX)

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

find_program(QSB_EXECUTABLE
    NAMES qsb qsb-qt6
    HINTS
        "${Qt6_DIR}/../../../bin"
        "${Qt6_DIR}/../../../libexec/qt6"
        /usr/lib64/qt6/bin
        /usr/lib/qt6/bin
        /usr/libexec/qt6
        /usr/lib/x86_64-linux-gnu/qt6/bin
        /usr/lib/aarch64-linux-gnu/qt6/bin
    REQUIRED
)

if(COMMAND qt_policy)
    qt_policy(SET QTP0001 NEW)
endif()

pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET
    libavcodec
    libavformat
    libavutil
    libswscale
)

set(SHADER_OUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders")
file(MAKE_DIRECTORY "${SHADER_OUT_DIR}")

set(YUV_VERT_QSB "${SHADER_OUT_DIR}/yuv.vert.qsb")
set(YUV_FRAG_QSB "${SHADER_OUT_DIR}/yuv.frag.qsb")

add_custom_command(
    OUTPUT "${YUV_VERT_QSB}"
    COMMAND "${QSB_EXECUTABLE}" --qt6 -o "${YUV_VERT_QSB}" "${CMAKE_CURRENT_SOURCE_DIR}/src/shaders/yuv.vert"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/shaders/yuv.vert"
    COMMENT "Baking yuv.vert.qsb"
    VERBATIM
)

add_custom_command(
    OUTPUT "${YUV_FRAG_QSB}"
    COMMAND "${QSB_EXECUTABLE}" --qt6 -o "${YUV_FRAG_QSB}" "${CMAKE_CURRENT_SOURCE_DIR}/src/shaders/yuv.frag"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/shaders/yuv.frag"
    COMMENT "Baking yuv.frag.qsb"
    VERBATIM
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
        src/yuvvideonode.h
        src/yuvvideonode.cpp
)

qt_add_resources(videopaperplugin "videopaper_shaders"
    PREFIX "/org/videopaper/plasma6/shaders"
    BASE "${SHADER_OUT_DIR}"
    FILES
        "${YUV_VERT_QSB}"
        "${YUV_FRAG_QSB}"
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
    ${CMAKE_DL_LIBS}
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
