import QtQuick
import org.kde.plasma.plasmoid
import org.videopaper.plasma6.private

WallpaperItem {
    id: root

    readonly property bool isLockScreen: {
        const args = Qt.application.arguments;
        return args && args.length > 0 && args[0].indexOf("kscreenlocker") !== -1;
    }

    readonly property int pauseMode: root.configuration.PauseMode ?? 0

    readonly property bool shouldPlay: {
        if (isLockScreen || pauseMode === 2) {
            return true;
        }
        const monitor = windowMonitorLoader.item;
        if (!monitor) {
            return true;
        }
        if (pauseMode === 0) {
            return !monitor.maximizedExists;
        }
        if (pauseMode === 1) {
            return !monitor.visibleExists;
        }
        return true;
    }

    Loader {
        id: windowMonitorLoader
        active: !root.isLockScreen && root.pauseMode !== 2
        source: "WindowMonitor.qml"
        onLoaded: {
            item.screenGeometry = Qt.binding(() => {
                if (root.parent && root.parent.screenGeometry) {
                    return root.parent.screenGeometry;
                }
                return Qt.rect(Screen.virtualX, Screen.virtualY, Screen.width, Screen.height);
            });
            item.activeScreenOnly = Qt.binding(() => root.configuration.ActiveScreenOnly ?? true);
        }
    }

    Rectangle {
        anchors.fill: parent
        color: root.configuration.BackgroundColor ?? "#000000"

        LiteVideoItem {
            id: video
            anchors.fill: parent
            source: root.configuration.VideoPath ?? ""
            fillMode: root.configuration.FillMode ?? 0
            unloadWhenPaused: root.configuration.UnloadWhenPaused ?? true
            maxFps: root.configuration.MaxFps ?? 0
            decodeMode: root.configuration.DecodeMode ?? 0
            playing: root.shouldPlay
        }
    }
}
