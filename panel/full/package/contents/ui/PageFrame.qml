import QtQuick
import QtQuick.Window
import DevIslandFeaturesV0350 1.0

Item {
    id: frame
    required property var deck
    required property int index
    property bool ready: false
    readonly property bool selected: deck.currentIndex===index
    width: parent ? parent.width : 0
    height: parent ? parent.height : 0
    x: !deck.coucouMotion && deck.motionStyle==="slide" ? (selected ? deck.dragOffset : index<deck.currentIndex ? -40 : 40) : 0
    CoucouMotion {id:motion;window:frame.Window.window;enabled:frame.deck.coucouMotion && frame.deck.animationsEnabled;target:frame.selected?1:0;response:0.32;damping:1;closeDuration:180;cubicIn:true}
    scale:deck.coucouMotion?0.97+0.03*motion.value:1
    opacity: deck.coucouMotion?Math.max(0,Math.min(1,motion.value)):selected?1:0
    readonly property bool transitioning: slide.running || fade.running
        || (deck.coucouMotion && motion.running && Math.abs(motion.target - motion.value) > 0.005)
    visible: selected || transitioning
    enabled: selected && !deck.dragging
    z: selected ? 1 : 0
    Component.onCompleted: ready=true
    Behavior on x {
        enabled: frame.ready && !frame.deck.coucouMotion && frame.deck.animationsEnabled && frame.deck.motionStyle==="slide" && !frame.deck.dragging
        XAnimator {id:slide;duration:280;easing.type:Easing.OutCubic}
    }
    Behavior on opacity {
        enabled: frame.ready && !frame.deck.coucouMotion && frame.deck.animationsEnabled
        OpacityAnimator {id:fade;duration:frame.deck.motionStyle==="slide"?240:frame.deck.motionStyle==="fade"?180:120;easing.type:Easing.InOutSine}
    }
}
