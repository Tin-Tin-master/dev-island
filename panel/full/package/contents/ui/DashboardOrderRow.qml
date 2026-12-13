import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as Controls

Item {
    id: row
    required property var modelData
    required property string group
    required property bool shown
    property string pinKey: ""
    property bool pinned: false
    signal pinRequested()
    signal toggled()
    signal step(int direction)
    signal reorder(string sourceId, string targetId)
    Layout.fillWidth: true
    implicitHeight: actions.implicitHeight
    RowLayout {
        id: actions
        anchors.fill: parent
        anchors.rightMargin: 28
        Controls.CheckBox {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            text: row.modelData.title || row.modelData.label || row.modelData.name
            checked: row.shown
            onToggled: row.toggled()
        }
        IslandToolButton {
            visible: !!row.pinKey
            icon.name: row.pinned ? "window-unpin" : "window-pin"
            Accessible.name: (row.pinned ? qsTr("Unpin %1") : qsTr("Pin %1")).arg(row.modelData.title || row.modelData.label || row.modelData.name)
            onClicked: row.pinRequested()
        }
        IslandToolButton { text: "↑"; Accessible.name: qsTr("Move up"); onClicked: row.step(-1) }
        IslandToolButton { text: "↓"; Accessible.name: qsTr("Move down"); onClicked: row.step(1) }
    }
    DashboardDragTarget {
        group: row.group
        entryId: row.modelData.id
        onReorder: (sourceId, targetId) => row.reorder(sourceId, targetId)
    }
}
