import QtQuick
import QtQuick.Window

// This window lives on the parent's private Wayland display. It is rendered
// into the current Island surface, never placed on the desktop by KWin.
Window {
    id:root
    required property var policy
    required property var clipboardChannel
    property bool spotify:false
    property bool standalone:false
    property bool lowMemory:false
    width:900;height:600
    visible:true
    color:"#121212"
    flags:standalone?Qt.Window:(Qt.Window | Qt.FramelessWindowHint)
    title:spotify?"Spotify":policy.title
    Loader {
        id:content;anchors.fill:parent
        // Embedded sessions have an owned, locked data directory. Independent
        // popout processes keep their existing memory-only profile instead of
        // racing to open one shared Chromium profile directory.
        Component.onCompleted:{
            const properties={policy:root.policy,clipboardChannel:root.clipboardChannel};
            properties.rememberSignIn=!root.standalone;
            properties.lowMemory=root.lowMemory;
            setSource(root.spotify?"SpotifyWebPane.qml":"ServiceWebPane.qml",properties);
        }
        onLoaded:if(item.focusWeb)item.focusWeb()
        Connections {target:content.item;function onEndSessionRequested(){Qt.quit();}}
    }
}
