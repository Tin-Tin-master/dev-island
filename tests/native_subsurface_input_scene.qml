import QtQuick
import QtWayland.Compositor
Item {
    required property var session
    property QtObject compositor:QtObject {}
    signal activationRequested()
    Rectangle {anchors.fill:parent;color:"#245b32"}
    ShellSurfaceItem {
        id:shell;anchors.fill:parent;visible:true;enabled:true
        Keys.onPressed:event=>{session.hostFailed("Shell:"+event.key+":"+event.modifiers+":"+event.text);event.accepted=true;}
        WaylandQuickItem {
            id:child;anchors.fill:parent;visible:true;enabled:true
            MouseArea {anchors.fill:parent;onPressed:child.forceActiveFocus()}
        }
    }
}
