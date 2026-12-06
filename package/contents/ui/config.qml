import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Dialogs
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.kquickcontrols as KQuickControls
import org.videopaper.plasma6.private

ColumnLayout {
    id: root

    property var parentLayout
    property alias formLayout: settingsForm

    property string cfg_VideoPath
    property int cfg_FillMode: 0
    property int cfg_PauseMode: 0
    property bool cfg_ActiveScreenOnly: true
    property bool cfg_UnloadWhenPaused: true
    property int cfg_MaxFps: 0
    property color cfg_BackgroundColor: "#000000"

    readonly property string repoUrl: "https://github.com/JSH32/videopaper-plasma6"

    function fileBasename(path) {
        if (!path) {
            return "";
        }
        const cleaned = path.replace(/^file:\/\//, "");
        const parts = cleaned.split("/");
        return parts[parts.length - 1] || cleaned;
    }

    spacing: Kirigami.Units.largeSpacing

    RowLayout {
        Layout.fillWidth: true
        spacing: Kirigami.Units.smallSpacing

        Image {
            source: Qt.resolvedUrl("../images/logo.svg")
            sourceSize.width: 28
            sourceSize.height: 28
            Layout.preferredWidth: 28
            Layout.preferredHeight: 28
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
        Layout.fillWidth: true
        Layout.preferredHeight: 204
        radius: 4
        color: root.cfg_BackgroundColor
        border.width: 1
        border.color: Qt.alpha(Kirigami.Theme.textColor, 0.16)
        clip: true

        LiteVideoItem {
            anchors.fill: parent
            anchors.margins: 1
            source: root.cfg_VideoPath
            fillMode: root.cfg_FillMode
            playing: root.visible && root.cfg_VideoPath.length > 0
            unloadWhenPaused: true
            maxFps: 24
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
            visible: root.cfg_VideoPath.length > 0
            anchors.left: parent.left
            anchors.bottom: parent.bottom
            anchors.margins: Kirigami.Units.smallSpacing + 2
            radius: Kirigami.Units.cornerRadius
            color: Qt.rgba(0, 0, 0, 0.62)
            implicitWidth: previewCaption.implicitWidth + 14
            implicitHeight: previewCaption.implicitHeight + 6

            QQC2.Label {
                id: previewCaption
                anchors.centerIn: parent
                text: root.fileBasename(root.cfg_VideoPath)
                color: "#F1F5F9"
                font: Kirigami.Theme.smallFont
                elide: Text.ElideMiddle
                maximumLineCount: 1
            }
        }
    }

    Kirigami.FormLayout {
        id: settingsForm
        Layout.fillWidth: true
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
                text: root.cfg_VideoPath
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
                model: ["Crop", "Fit", "Stretch"]
                delegate: QQC2.Button {
                    required property int index
                    required property string modelData
                    text: modelData
                    checkable: true
                    checked: root.cfg_FillMode === index
                    QQC2.ButtonGroup.group: fillModeGroup
                    onClicked: root.cfg_FillMode = index
                }
            }
        }

        KQuickControls.ColorButton {
            Kirigami.FormData.label: "Background color:"
            color: root.cfg_BackgroundColor
            onColorChanged: root.cfg_BackgroundColor = color
        }

        Kirigami.Separator {
            Kirigami.FormData.isSection: true
            Kirigami.FormData.label: "Performance & VRAM"
        }

        QQC2.ComboBox {
            Kirigami.FormData.label: "Pause playback when:"
            model: ["Maximized or fullscreen window", "Any visible window", "Never"]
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

        ColumnLayout {
            Kirigami.FormData.label: "VRAM unloading:"
            spacing: 2

            QQC2.CheckBox {
                text: "Unload decoder & release GPU texture when paused"
                checked: root.cfg_UnloadWhenPaused
                onToggled: root.cfg_UnloadWhenPaused = checked
            }

            QQC2.Label {
                text: "Frees all wallpaper VRAM (0 MB) while games or fullscreen apps are active."
                opacity: 0.68
                font: Kirigami.Theme.smallFont
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }
        }

        RowLayout {
            Kirigami.FormData.label: "FPS cap:"
            spacing: Kirigami.Units.smallSpacing

            QQC2.SpinBox {
                from: 0
                to: 120
                stepSize: 5
                value: root.cfg_MaxFps
                onValueModified: root.cfg_MaxFps = value
            }

            QQC2.Label {
                text: root.cfg_MaxFps === 0 ? "Native" : "fps"
                opacity: 0.72
            }

            Repeater {
                model: [
                    { label: "Native", value: 0 },
                    { label: "30", value: 30 },
                    { label: "60", value: 60 }
                ]
                delegate: QQC2.ToolButton {
                    required property var modelData
                    text: modelData.label
                    checkable: true
                    checked: root.cfg_MaxFps === modelData.value
                    onClicked: root.cfg_MaxFps = modelData.value
                }
            }
        }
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
