import QtQuick

// Keep the native auto-hide policy inhibited while the inline drawer is open.
// Status is transient: never rewrite Plasma's saved hiding configuration.
QtObject {
    id: lease
    required property var containment
    required property int holdStatus
    property bool active: false
    property bool restoreAllowed: true
    property var owner: null
    property int previousStatus: 0
    property bool owned: false
    property bool updating: false

    function release() {
        if (updating) return;
        updating = true;
        const target = owner;
        const restore = owned && target && target.status === holdStatus && restoreAllowed;
        owned = false;
        owner = null;
        if (restore) target.status = previousStatus;
        updating = false;
    }
    function update() {
        if (updating) return;
        if (!active || !containment) { release(); return; }
        if (owner && owner !== containment) release();
        if (containment.status >= holdStatus) return;
        updating = true;
        if (!owned) { previousStatus = containment.status; owner = containment; owned = true; }
        containment.status = holdStatus;
        updating = false;
    }
    onActiveChanged: update()
    onContainmentChanged: update()
    Component.onCompleted: update()
    Component.onDestruction: release()
    property Connections statusWatcher: Connections {
        target: lease.active ? lease.containment : null
        function onStatusChanged() { lease.update(); }
    }
}
