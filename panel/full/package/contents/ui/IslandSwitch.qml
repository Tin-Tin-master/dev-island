import QtQuick
import QtQuick.Controls.Basic as QQC2

QQC2.Switch {
    id: control
    indicator: Rectangle {
        implicitWidth: 36
        implicitHeight: 20
        x: control.leftPadding
        y: (control.height - height) / 2
        radius: 10
        color: control.checked ? control.palette.highlight : control.palette.button
        border.color: control.palette.mid
        Rectangle {
            width: 14; height: 14; radius: 7
            x: control.checked ? parent.width - width - 3 : 3
            y: 3
            color: control.checked ? control.palette.highlightedText : control.palette.windowText
        }
    }
}
