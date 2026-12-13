import QtQuick
import QtQuick.Controls.Basic as Controls

DropArea {
    id: target
    required property string group
    required property string entryId
    signal reorder(string sourceId, string targetId)
    anchors.fill: parent
    keys: ["dev-island-order-" + group]
    onDropped: event => {
        const sourceId = event.source.entryId
        if (sourceId !== entryId) {
            event.accept(Qt.MoveAction)
            reorder(sourceId, entryId)
        }
    }
    Rectangle {
        anchors.fill: parent
        visible: target.containsDrag && target.drag.source !== target
        color: "transparent"
        border.width: 2
        border.color: hint.palette.highlight
        radius: 6
    }
    Controls.Label {
        id: hint
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        width: 28
        height: parent.height
        text: "⠿"
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        Accessible.name: qsTr("Drag to reorder")
        color: palette.placeholderText
        MouseArea {
            id: grip
            anchors.fill: parent
            cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
            preventStealing: true
            drag.target: marker
            onPressed: mouse => { marker.x = mouse.x; marker.y = mouse.y }
            onReleased: marker.Drag.drop()
            onCanceled: marker.Drag.cancel()
            Controls.ToolTip.visible: containsMouse && !pressed
            Controls.ToolTip.text: hint.Accessible.name
            hoverEnabled: true
            Item {
                id: marker
                width: 1
                height: 1
                Drag.active: grip.drag.active
                Drag.source: target
                Drag.keys: target.keys
                Drag.supportedActions: Qt.MoveAction
            }
        }
    }
}
