import QtQuick

Item {
    objectName:"webLifecycleFixture"
    required property var session
    required property var sessionActions
    property var assistantController:null
    property var resourceSettings: ({})
    property string sectionId:""
    property int headerTrim:0
    property bool accountWindowOpen:false
    property bool accountWindowBusy:false
    readonly property bool focused:false
    readonly property bool interacting:false
    readonly property bool popupOpen:false
    signal activationRequested()
    signal accountWindowShown()
    signal accountReturned()
    Rectangle {anchors.fill:parent;color:"#14251c"}
}
