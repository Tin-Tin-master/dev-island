import QtQuick
Item {signal activationRequested();required property var session;property QtObject compositor:QtObject {}
Rectangle {anchors.fill:parent;color:"#245b32"}
Rectangle {width:parent.width;height:32;color:"#dd3322"}
MouseArea {
    anchors.fill:parent
    acceptedButtons:Qt.AllButtons
    onClicked:mouse=>session.hostFailed((mouse.button===Qt.RightButton?"Context:":"Pointer:")+Math.round(mouse.y))
    onDoubleClicked:mouse=>session.hostFailed("Double:"+Math.round(mouse.y))
}
}
