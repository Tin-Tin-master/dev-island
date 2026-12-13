import QtQuick
Item {
    required property var session
    property int topInset:0
    readonly property bool ready: true
    readonly property bool focused: activeFocus
    signal activationRequested()
    signal hostError(string message)
    function start(){return session.start();}
    function focusClient() { forceActiveFocus(); activationRequested(); }
    function fit() {}
}
