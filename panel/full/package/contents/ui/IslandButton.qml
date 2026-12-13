import QtQuick
import QtQuick.Controls.Basic as QQC2

QQC2.Button {
    id: control
    property bool animationsEnabled: false
    implicitHeight: 36
    leftPadding: 12
    rightPadding: 12
    font.pixelSize: 12
    background: Rectangle {
        radius: 9
        color: control.down ? control.palette.mid : control.checked || control.highlighted ? control.palette.highlight
            : control.hovered ? control.palette.alternateBase : control.flat ? "transparent" : control.palette.button
        border.width: control.activeFocus ? 2 : 1
        border.color: control.activeFocus ? control.palette.highlight : control.palette.mid
        opacity: control.enabled ? 1 : 0.45
        Behavior on color { enabled: control.animationsEnabled; ColorAnimation { duration: 130 } }
    }
}
