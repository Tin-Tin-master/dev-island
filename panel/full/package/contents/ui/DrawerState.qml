import QtQuick

// Visibility only: presentation ownership stays in ModeState/SessionControl.
// Adapted from Coucou's cancelable hover FSM; see third_party/coucou/NOTICE.
QtObject {
    id: state
    property string selectedGroup: ""
    property string selectedTab: "shortcuts"
    property bool interacting: false
    property bool shelfOpen: false
    property bool canDismiss: false
    property bool handoffOnClose: false
    signal jarvisTailRequested()
    signal presentationCloseRequested()
    signal hoverOpenRequested()
    function requestClose(){if(handoffOnClose)presentationCloseRequested();else close();}
    function collapse(){close();}
    property bool active: true
    property bool openAllowed: true
    property bool hoverEnabled: false
    property bool editing: false
    property bool opened: false
    property bool openedByHover: false
    property bool pinned: false
    property bool hovered: false
    property bool contentHovered: false
    property bool popupOpen: false
    property bool controlPopupOpen: false
    property bool triggerHovered: false
    property bool hoverBlocked: false
    property bool pendingActivation: false
    property int openDelay: 200
    property int closeDelay: 700
    property int revision: 0
    readonly property bool pointerInside: hovered || contentHovered || triggerHovered
    readonly property bool heldOpen: shelfOpen || pinned || editing || interacting || popupOpen || controlPopupOpen
    readonly property string phase: !active ? "inactive" : opened ? (closeTimer.running ? "close-pending" : "open") : (openTimer.running ? "open-pending" : "collapsed")
    readonly property var holdReasons: {
        const reasons=[];
        if(pinned)reasons.push("pinned");if(editing)reasons.push("editing");
        if(interacting)reasons.push("interaction");if(popupOpen || controlPopupOpen)reasons.push("popup");
        if(pointerInside)reasons.push("pointer");return reasons;
    }
    function open(){if(!active || !openAllowed)return;hoverBlocked=false;openedByHover=false;opened=true;reconcile();}
    function openHovered(){open();if(opened)openedByHover=true;}
    function userInteracted(){openedByHover=false;reconcile();}
    function close(){
        hoverBlocked=triggerHovered;
        shelfOpen=false;opened=false;pinned=false;editing=false;pendingActivation=false;openedByHover=false;
        reconcile();
    }
    function windowActivated(){
        if(!pendingActivation)return;pendingActivation=false;
        if(!pinned && !editing && !interacting && !popupOpen && !controlPopupOpen)close();
    }
    function cancelTimers(){++revision;openTimer.stop();closeTimer.stop();}
    function reconcile(){
        cancelTimers();
        if(!active)return;
        if(!opened){
            if(openAllowed && hoverEnabled && triggerHovered && !hoverBlocked && !editing){openTimer.ticket=revision;openTimer.start();}
        }else if(!heldOpen && !pointerInside){closeTimer.ticket=revision;closeTimer.start();}
    }
    // Compatibility with callers that explicitly re-evaluate close guards.
    function updateTimer(){reconcile();}
    onPointerInsideChanged:reconcile()
    onHeldOpenChanged:reconcile()
    onSelectedTabChanged:pendingActivation=false
    onActiveChanged:reconcile()
    onOpenAllowedChanged:reconcile()
    onHoverEnabledChanged:reconcile()
    onOpenDelayChanged:reconcile()
    onCloseDelayChanged:reconcile()
    onOpenedChanged:{if(!opened)openedByHover=false;reconcile();}
    onEditingChanged:reconcile()
    onInteractingChanged:reconcile()
    onPinnedChanged:reconcile()
    onHoveredChanged:reconcile()
    onContentHoveredChanged:reconcile()
    onPopupOpenChanged:reconcile()
    onControlPopupOpenChanged:reconcile()
    onTriggerHoveredChanged:{if(!triggerHovered)hoverBlocked=false;reconcile();}
    property Timer openTimer: Timer {
        property int ticket: -1
        interval: Math.max(0,state.openDelay)
        onTriggered:if(ticket===state.revision && state.active && state.openAllowed && state.hoverEnabled && state.triggerHovered && !state.hoverBlocked && !state.opened){state.hoverOpenRequested();}
    }
    property Timer closeTimer: Timer {
        property int ticket: -1
        interval: Math.max(0,state.closeDelay)
        onTriggered:if(ticket===state.revision && state.active && state.opened && !state.heldOpen && !state.pointerInside)state.close()
    }
}
