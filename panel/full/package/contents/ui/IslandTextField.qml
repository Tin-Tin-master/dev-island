import QtQuick
import QtQuick.Controls.Basic as QQC2

QQC2.TextField {
    id: control
    implicitHeight: 38
    leftPadding: 12
    rightPadding: 12
    background: Rectangle {
        radius: 9
        color: control.palette.base
        border.width: control.activeFocus ? 2 : 1
        border.color: control.activeFocus ? control.palette.highlight : control.palette.mid
    }
}
