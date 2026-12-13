import QtQuick
import DevIslandFeaturesV0350 1.0
NativeHostView {
    readonly property bool focused: activeFocus
    signal controlsFocusRequested()
    sceneSource: Qt.resolvedUrl("NativeAppHost.qml")
    Keys.onPressed: event => {
        if (event.key === Qt.Key_F6 && event.modifiers === Qt.ShiftModifier) {
            event.accepted = true
            controlsFocusRequested()
        }
    }
}
