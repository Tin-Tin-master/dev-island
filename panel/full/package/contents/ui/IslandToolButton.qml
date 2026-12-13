import QtQuick
import QtQuick.Controls.Basic as QQC2

QQC2.ToolButton {
    id: control
    implicitWidth: Math.max(34, implicitContentWidth + 20)
    implicitHeight: 34
    font.pixelSize: 12
    background: Rectangle {
        radius: 9
        color: control.down || control.checked ? control.palette.highlight : control.hovered ? control.palette.alternateBase : "transparent"
        border.width: control.activeFocus ? 2 : 0
        border.color: control.palette.highlight
    }
}
