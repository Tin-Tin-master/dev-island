import QtQuick
import QtQuick.Controls.Basic as QQC2

QQC2.ComboBox {
    id: control
    implicitWidth: 160
    implicitHeight: 36
    leftPadding: 12
    indicator: QQC2.Label {
        width: 28
        height: control.height
        x: control.width - width - 4
        text: "⌄"
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        font.pixelSize: 18
        color: control.palette.placeholderText
        Accessible.ignored: true
    }
    background: Rectangle {
        radius: 9
        color: control.palette.base
        border.width: control.activeFocus ? 2 : 1
        border.color: control.activeFocus ? control.palette.highlight : control.palette.mid
    }
}
