import QtQuick

Item {
    id: deck
    default property alias pages: layer.data
    property int currentIndex: 0
    property bool animationsEnabled: true
    property string motionStyle: "minimal"
    property bool interactive: true
    property bool coucouMotion: false
    property real dragOffset: 0
    readonly property bool dragging: drag.active
    readonly property bool moving: drag.active || (currentItem !== null && currentItem.transitioning)
    readonly property Item currentItem: layer.children[currentIndex] || null
    signal swipeRequested(int direction)
    clip: true
    // Pages overlap at fixed sizes. Only scene-graph opacity/x are animated;
    // there is no ListView delegate positioning or layout on every slide frame.
    readonly property Item pageLayer: Item {id:layer;parent:deck;anchors.fill:parent}
    function cancelGesture(){dragOffset=0;}
    DragHandler {
        id: drag
        target: null
        acceptedButtons: Qt.LeftButton
        enabled: deck.interactive
        yAxis.enabled: false
        onActiveTranslationChanged: if(active)deck.dragOffset=Math.max(-64,Math.min(64,activeTranslation.x*0.35))
        onActiveChanged: {
            if(active)deck.dragOffset=0;
            else {
                const distance=deck.dragOffset;
                deck.dragOffset=0;
                if(Math.abs(distance)>=24)deck.swipeRequested(distance<0?1:-1);
            }
        }
    }
}
