import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.plasma.plasmoid
import org.kde.kirigami as Kirigami
import "backend" as Island

PlasmoidItem {
    id: root
    Plasmoid.icon: "applications-development"
    toolTipMainText: "Dev Island"
    toolTipSubText: "Shortcuts · native panel preview"
    preferredRepresentation: compactRepresentation

    Island.PanelBackend { id: backend }
    onExpandedChanged: if (expanded) backend.reload()

    compactRepresentation: Item {
        id: compact
        Layout.minimumWidth: 112
        Layout.preferredWidth: 124
        Layout.fillHeight: true
        HoverHandler { id: hover }
        Timer {
            interval: 220
            running: hover.hovered && !root.expanded
            onTriggered: root.expanded = true
        }
        Rectangle {
            anchors.fill: parent
            anchors.margins: 3
            radius: height / 2
            color: hover.hovered || root.expanded ? "#29413b" : "#17272d"
            border.color: "#4c897e"
        }
        RowLayout {
            anchors.centerIn: parent
            spacing: 7
            Rectangle { width: 6; height: 6; radius: 3; color: "#75e0bd" }
            QQC2.Label { text: "Dev Island" }
        }
        TapHandler { onTapped: root.expanded = !root.expanded }
    }

    fullRepresentation: ColumnLayout {
        Layout.minimumWidth: 320
        Layout.preferredWidth: 420
        Layout.minimumHeight: 180
        Layout.preferredHeight: 370
        Layout.maximumHeight: 650
        spacing: Kirigami.Units.smallSpacing
        RowLayout {
            Layout.fillWidth: true
            QQC2.Label { text: "Dev Island"; font.bold: true; Layout.fillWidth: true }
            QQC2.ToolButton { text: "↻"; Accessible.name: "Reload shortcuts"; onClicked: backend.reload() }
            QQC2.ToolButton { text: "×"; Accessible.name: "Close"; onClicked: root.expanded = false }
        }
        QQC2.ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: availableWidth
            clip: true
            ColumnLayout {
                width: parent.width
                Repeater {
                    model: backend.entries
                    delegate: QQC2.ItemDelegate {
                        required property var modelData
                        Layout.fillWidth: true
                        text: modelData.label + "  ·  " + modelData.target
                        onClicked: backend.activate(modelData.id)
                    }
                }
            }
        }
        QQC2.Label {
            Layout.fillWidth: true
            text: backend.status
            color: backend.hasError ? Kirigami.Theme.negativeTextColor : Kirigami.Theme.disabledTextColor
            wrapMode: Text.Wrap
        }
        QQC2.Label {
            Layout.fillWidth: true
            text: "Edit shortcuts in the standalone Dev Island. Reopen this popup to refresh."
            font.pointSize: Kirigami.Theme.smallFont.pointSize
            wrapMode: Text.Wrap
        }
    }
}
