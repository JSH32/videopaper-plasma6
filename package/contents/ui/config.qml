import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Dialogs
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.kquickcontrols as KQuickControls
import org.videopaper.plasma6.private

ColumnLayout {
    id: root

    property var configDialog
    property var wallpaperConfiguration
    property var parentLayout
    property var screen
    property var screenSize: Qt.size(Screen.width, Screen.height)
    property alias formLayout: settingsForm
    signal configurationChanged()

    property string cfg_VideoPath
    property string cfg_VideoPathDefault: ""
    property int cfg_FillMode: 0
    property int cfg_FillModeDefault: 0
    property int cfg_PauseMode: 0
    property int cfg_PauseModeDefault: 0
    property bool cfg_ActiveScreenOnly: true
    property bool cfg_ActiveScreenOnlyDefault: true
    property bool cfg_UnloadWhenPaused: true
    property bool cfg_UnloadWhenPausedDefault: true
    property int cfg_MaxFps: 0
    property int cfg_MaxFpsDefault: 0
    property int cfg_DecodeMode: 0
    property int cfg_DecodeModeDefault: 0
    property color cfg_BackgroundColor: "#000000"
    property color cfg_BackgroundColorDefault: "#000000"

    property bool previewPaused: false

    readonly property string repoUrl: "https://github.com/JSH32/videopaper-plasma6"
    readonly property real screenAspect: {
        if (screenSize && screenSize.width > 0 && screenSize.height > 0) {
            return screenSize.width / screenSize.height;
        }
        return 16.0 / 9.0;
    }

    function fileBasename(path) {
        if (!path) {
            return "";
        }
        const cleaned = path.replace(/^file:\/\//, "");
        const parts = cleaned.split("/");
        return parts[parts.length - 1] || cleaned;
    }

    function displayPath(path) {
        if (!path) {
            return "";
        }
        return path.replace(/^file:\/\//, "");
    }

    spacing: Kirigami.Units.largeSpacing

    RowLayout {
        readonly property real headerWidth: Math.min(Math.max(460, previewCard.Layout.preferredWidth), Math.max(240, root.width - Kirigami.Units.largeSpacing * 2))
        Layout.alignment: Qt.AlignHCenter
        Layout.fillWidth: true
        Layout.preferredWidth: headerWidth
        Layout.maximumWidth: headerWidth
        Layout.topMargin: Kirigami.Units.smallSpacing
        spacing: Kirigami.Units.smallSpacing

        Image {
            source: Qt.resolvedUrl("../images/logo.svg")
            sourceSize.width: 26
            sourceSize.height: 26
            Layout.preferredWidth: 26
            Layout.preferredHeight: 26
            fillMode: Image.PreserveAspectFit
            smooth: true
        }

        QQC2.Label {
            text: "videopaper"
            font.bold: true
            font.pointSize: Kirigami.Theme.defaultFont.pointSize + 1
            Layout.fillWidth: true
        }

        QQC2.ToolButton {
            text: "JSH32/videopaper-plasma6"
            icon.name: "internet-services"
            QQC2.ToolTip.visible: hovered
            QQC2.ToolTip.text: root.repoUrl
            onClicked: Qt.openUrlExternally(root.repoUrl)
        }
    }

    Rectangle {
        id: previewCard
        readonly property real maxPreviewWidth: Math.min(560, Math.max(240, root.width - Kirigami.Units.largeSpacing * 2))
        readonly property real maxPreviewHeight: 315
        readonly property real computedWidth: Math.min(maxPreviewWidth, maxPreviewHeight * root.screenAspect)
        readonly property real computedHeight: computedWidth / root.screenAspect

        Layout.alignment: Qt.AlignHCenter
        Layout.preferredWidth: Math.round(computedWidth)
        Layout.preferredHeight: Math.round(computedHeight)
        radius: 6
        color: root.cfg_BackgroundColor
        border.width: 1
        border.color: Qt.alpha(Kirigami.Theme.textColor, 0.18)
        clip: true

        HoverHandler {
            id: previewHover
        }

        LiteVideoItem {
            id: previewVideo
            anchors.fill: parent
            anchors.margins: 1
            source: root.cfg_VideoPath
            fillMode: root.cfg_FillMode
            playing: root.visible && root.cfg_VideoPath.length > 0 && !root.previewPaused
            unloadWhenPaused: false
            maxFps: 24
            decodeMode: root.cfg_DecodeMode
        }

        ColumnLayout {
            anchors.centerIn: parent
            visible: root.cfg_VideoPath.length === 0
            spacing: Kirigami.Units.smallSpacing

            Kirigami.Icon {
                Layout.alignment: Qt.AlignHCenter
                source: "video-x-generic"
                implicitWidth: 36
                implicitHeight: 36
                opacity: 0.6
            }

            QQC2.Label {
                Layout.alignment: Qt.AlignHCenter
                text: "No video selected"
                opacity: 0.75
            }

            QQC2.Button {
                Layout.alignment: Qt.AlignHCenter
                text: "Choose Video…"
                icon.name: "document-open"
                onClicked: fileDialog.open()
            }
        }

        Rectangle {
            readonly property color statusAccent: previewVideo.fallbackIsWarning
                ? "#FBBF24"
                : (previewVideo.activeBackend.indexOf("VA-API") === 0 ? "#4ADE80" : "#60A5FA")

            visible: root.cfg_VideoPath.length > 0 && previewVideo.activeBackend.length > 0
            anchors.left: parent.left
            anchors.top: parent.top
            anchors.margins: Kirigami.Units.smallSpacing + 2
            radius: Kirigami.Units.cornerRadius
            color: Qt.rgba(0, 0, 0, 0.65)
            border.width: 1
            border.color: Qt.alpha(statusAccent, 0.7)
            implicitWidth: statusPillLabel.implicitWidth + 14
            implicitHeight: statusPillLabel.implicitHeight + 6

            QQC2.Label {
                id: statusPillLabel
                anchors.centerIn: parent
                text: previewVideo.activeBackend
                color: "#F1F5F9"
                font: Kirigami.Theme.smallFont
            }
        }

        Rectangle {
            visible: root.cfg_VideoPath.length > 0 && (previewHover.hovered || root.previewPaused)
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: Kirigami.Units.smallSpacing + 2
            radius: Kirigami.Units.cornerRadius
            color: Qt.rgba(0, 0, 0, 0.65)
            implicitWidth: 30
            implicitHeight: 30

            QQC2.ToolButton {
                anchors.fill: parent
                icon.name: root.previewPaused ? "media-playback-start" : "media-playback-pause"
                icon.color: "#F1F5F9"
                QQC2.ToolTip.visible: hovered
                QQC2.ToolTip.text: root.previewPaused ? "Resume preview" : "Pause preview"
                onClicked: root.previewPaused = !root.previewPaused
            }
        }

        Rectangle {
            visible: root.cfg_VideoPath.length > 0
            anchors.left: parent.left
            anchors.bottom: parent.bottom
            anchors.margins: Kirigami.Units.smallSpacing + 2
            radius: Kirigami.Units.cornerRadius
            color: Qt.rgba(0, 0, 0, 0.65)
            implicitWidth: captionRow.implicitWidth + 14
            implicitHeight: captionRow.implicitHeight + 6

            RowLayout {
                id: captionRow
                anchors.centerIn: parent
                spacing: 5

                Kirigami.Icon {
                    source: "video-x-generic"
                    implicitWidth: 14
                    implicitHeight: 14
                    color: "#CBD5E1"
                    isMask: true
                }

                QQC2.Label {
                    text: root.fileBasename(root.cfg_VideoPath)
                    color: "#F1F5F9"
                    font: Kirigami.Theme.smallFont
                    elide: Text.ElideMiddle
                    maximumLineCount: 1
                }
            }
        }

        Rectangle {
            visible: root.screenSize && root.screenSize.width > 0 && root.screenSize.height > 0
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: Kirigami.Units.smallSpacing + 2
            radius: Kirigami.Units.cornerRadius
            color: Qt.rgba(0, 0, 0, 0.55)
            implicitWidth: resLabel.implicitWidth + 12
            implicitHeight: resLabel.implicitHeight + 6

            QQC2.Label {
                id: resLabel
                anchors.centerIn: parent
                text: Math.round(root.screenSize.width) + "×" + Math.round(root.screenSize.height)
                color: "#CBD5E1"
                font: Kirigami.Theme.smallFont
            }
        }
    }

    Kirigami.FormLayout {
        id: settingsForm
        Layout.fillWidth: true
        Layout.maximumWidth: 640
        Layout.alignment: Qt.AlignHCenter
        Layout.leftMargin: Kirigami.Units.largeSpacing
        Layout.rightMargin: Kirigami.Units.largeSpacing
        wideMode: root.width >= 520
        twinFormLayouts: root.parentLayout ? [root.parentLayout] : []

        Kirigami.Separator {
            Kirigami.FormData.isSection: true
            Kirigami.FormData.label: "Media"
        }

        RowLayout {
            Kirigami.FormData.label: "Video file:"
            Layout.fillWidth: true

            QQC2.TextField {
                Layout.fillWidth: true
                placeholderText: "/path/to/wallpaper.mp4"
                text: root.displayPath(root.cfg_VideoPath)
                onTextEdited: root.cfg_VideoPath = text
            }

            QQC2.Button {
                text: "Browse…"
                icon.name: "document-open"
                onClicked: fileDialog.open()
            }

            QQC2.ToolButton {
                icon.name: "edit-clear"
                enabled: root.cfg_VideoPath.length > 0
                QQC2.ToolTip.visible: hovered
                QQC2.ToolTip.text: "Clear video"
                onClicked: root.cfg_VideoPath = ""
            }
        }

        RowLayout {
            Kirigami.FormData.label: "Fill mode:"
            spacing: 0

            QQC2.ButtonGroup {
                id: fillModeGroup
            }

            Repeater {
                model: [
                    { label: "Crop", icon: "view-fullscreen" },
                    { label: "Fit", icon: "zoom-fit-best" },
                    { label: "Stretch", icon: "transform-scale" }
                ]
                delegate: QQC2.Button {
                    required property int index
                    required property var modelData
                    text: modelData.label
                    icon.name: modelData.icon
                    checkable: true
                    checked: root.cfg_FillMode === index
                    QQC2.ButtonGroup.group: fillModeGroup
                    onClicked: root.cfg_FillMode = index
                }
            }
        }

        RowLayout {
            Kirigami.FormData.label: "Background color:"
            spacing: Kirigami.Units.smallSpacing

            KQuickControls.ColorButton {
                color: root.cfg_BackgroundColor
                onColorChanged: root.cfg_BackgroundColor = color
            }

            QQC2.Label {
                text: "Shown when letterboxing or unloaded"
                opacity: 0.65
                font: Kirigami.Theme.smallFont
            }
        }

        Kirigami.Separator {
            Kirigami.FormData.isSection: true
            Kirigami.FormData.label: "Performance & VRAM"
        }

        QQC2.ComboBox {
            Kirigami.FormData.label: "Pause playback:"
            model: ["When a window is maximized or fullscreen", "When any window is visible", "Never"]
            currentIndex: root.cfg_PauseMode
            onActivated: index => root.cfg_PauseMode = index
        }

        QQC2.CheckBox {
            Kirigami.FormData.label: "Monitor scope:"
            text: "Only check windows on this monitor"
            checked: root.cfg_ActiveScreenOnly
            enabled: root.cfg_PauseMode !== 2
            onToggled: root.cfg_ActiveScreenOnly = checked
        }

        QQC2.CheckBox {
            Kirigami.FormData.label: "VRAM saving:"
            text: "Unload decoder & release GPU texture when paused"
            checked: root.cfg_UnloadWhenPaused
            onToggled: root.cfg_UnloadWhenPaused = checked
        }

        QQC2.Label {
            text: "Drops wallpaper VRAM to 0 MB while games or fullscreen apps are active."
            opacity: 0.65
            font: Kirigami.Theme.smallFont
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
            Layout.topMargin: -Kirigami.Units.smallSpacing
        }

        QQC2.ComboBox {
            Kirigami.FormData.label: "Video decoder:"
            model: ["Auto (VA-API on AMD/Intel, CPU on NVIDIA)", "CPU only", "VA-API (hardware)"]
            currentIndex: root.cfg_DecodeMode
            onActivated: index => root.cfg_DecodeMode = index
        }

        QQC2.Label {
            visible: previewVideo.activeBackend.length > 0 && !previewVideo.fallbackIsWarning && previewVideo.fallbackReason.length > 0
            text: previewVideo.fallbackReason
            opacity: 0.65
            font: Kirigami.Theme.smallFont
            wrapMode: Text.WordWrap
            Layout.fillWidth: true
            Layout.topMargin: -Kirigami.Units.smallSpacing
        }

        Kirigami.InlineMessage {
            visible: previewVideo.fallbackIsWarning && previewVideo.fallbackReason.length > 0
            type: Kirigami.MessageType.Warning
            text: previewVideo.fallbackReason
            Layout.fillWidth: true
        }

        RowLayout {
            Kirigami.FormData.label: "FPS cap:"
            spacing: 4

            QQC2.ButtonGroup {
                id: fpsPresetGroup
            }

            Repeater {
                model: [
                    { label: "Native", value: 0 },
                    { label: "24", value: 24 },
                    { label: "30", value: 30 },
                    { label: "60", value: 60 }
                ]
                delegate: QQC2.ToolButton {
                    required property var modelData
                    text: modelData.label
                    checkable: true
                    checked: root.cfg_MaxFps === modelData.value
                    QQC2.ButtonGroup.group: fpsPresetGroup
                    onClicked: root.cfg_MaxFps = modelData.value
                }
            }

            QQC2.SpinBox {
                from: 0
                to: 120
                stepSize: 5
                value: root.cfg_MaxFps
                onValueModified: root.cfg_MaxFps = value
            }
        }
    }

    Item {
        Layout.fillHeight: true
    }

    FileDialog {
        id: fileDialog
        title: "Select Wallpaper Video"
        nameFilters: ["Video files (*.mp4 *.webm *.mkv *.mov *.avi *.m4v)", "All files (*)"]
        onAccepted: {
            root.cfg_VideoPath = selectedFile.toString();
        }
    }
}
