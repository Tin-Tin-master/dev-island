import QtQuick
Item {
    objectName:"isolatedNativeScene"
    required property var session
    property QtObject compositor:QtObject {}
    signal activationRequested()
    Rectangle {anchors.fill:parent;color:"#245b32"}
    TextInput {anchors.fill:parent;verticalAlignment:TextInput.AlignVCenter;horizontalAlignment:TextInput.AlignHCenter;text:"fixture";focus:true;onTextEdited:session.hostFailed("Input:"+text)}
    Component.onDestruction:session.hostFailed("GUI teardown marker")
}
