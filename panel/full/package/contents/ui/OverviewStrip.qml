import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as QQC2

RowLayout {
    id: overview
    required property var backend
    signal pageRequested(string page)
    readonly property var player: backend.media || null
    readonly property var track: player ? player.track : ({})
    property date now: new Date()
    spacing: 10
    Timer { interval: 1000; running: overview.visible; repeat: true; onTriggered: overview.now = new Date() }
    IslandButton {
        Layout.fillWidth: true
        Layout.preferredWidth: 300
        Layout.fillHeight: true
        Accessible.name: "Open Music"
        onClicked: overview.pageRequested("music")
        contentItem: RowLayout {
            spacing: 10
            Rectangle {
                width: 48; height: 48; radius: 10
                color: overview.colorSet.button
                clip: true
                Image { anchors.fill: parent; source: overview.track.artUrl || ""; sourceSize.width:96;sourceSize.height:96;fillMode: Image.PreserveAspectCrop; asynchronous: true }
                QQC2.Label { anchors.centerIn: parent; visible: !overview.track.artUrl; text: "M"; font.pixelSize: 20; color: overview.colorSet.highlight }
            }
            ColumnLayout {
                spacing: 4
                QQC2.Label { text: "MUSIC"; font.pixelSize: 9; font.letterSpacing: 1.4; color: overview.colorSet.placeholderText }
                QQC2.Label { Layout.fillWidth: true; text: overview.track.title || "Your soundtrack"; elide: Text.ElideRight; font.bold: true; color: overview.colorSet.windowText }
                QQC2.Label { Layout.fillWidth: true; text: overview.track.artist || "Open player & lyrics"; elide: Text.ElideRight; font.pixelSize: 11; color: overview.colorSet.placeholderText }
            }
        }
    }
    IslandButton {
        Layout.preferredWidth: 164
        Layout.fillHeight: true
        onClicked: overview.pageRequested("shortcuts")
        contentItem: ColumnLayout {
            spacing: 3
            QQC2.Label { text: "WORKSPACE"; font.pixelSize: 9; font.letterSpacing: 1.4; color: overview.colorSet.placeholderText }
            QQC2.Label { text: overview.backend.entries.length + " shortcuts"; font.pixelSize: 17; font.bold: true; color: overview.colorSet.windowText }
            QQC2.Label { text: overview.backend.entries.filter(entry => entry.kind === "project").length + " projects"; font.pixelSize: 11; color: overview.colorSet.placeholderText }
        }
    }
    Rectangle {
        Layout.preferredWidth: 148
        Layout.fillHeight: true
        radius: 10
        color: overview.colorSet.base
        border.color: overview.colorSet.mid
        Column {
            anchors.centerIn: parent
            spacing: 5
            QQC2.Label { anchors.horizontalCenter: parent.horizontalCenter; text: Qt.formatDateTime(overview.now, "HH:mm"); font.pixelSize: 25; font.weight: Font.Medium; color: overview.colorSet.windowText }
            QQC2.Label { anchors.horizontalCenter: parent.horizontalCenter; text: Qt.formatDateTime(overview.now, "ddd, d MMM"); font.pixelSize: 11; color: overview.colorSet.placeholderText }
        }
    }
    // Carry the Control palette without imposing another visual surface.
    required property var colorSet
}
