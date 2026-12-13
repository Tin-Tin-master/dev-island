import QtQuick

// A panel can downgrade its containment status after another applet changes.
// Keep keyboard interactivity while this drawer owns an explicit input request.
// A native popup suspends ownership without resetting that popup's status.
QtObject {
    id: lease
    required property var containment
    required property int acceptingStatus
    property bool active: false
    property bool suspended: false
    property var owner: null
    property int previousStatus: 0
    property bool owned: false
    property bool updating: false

    function release() {
        if (updating) return;
        updating = true;
        const target = owner;
        const restore = owned && target && !suspended && target.status === acceptingStatus;
        owned = false;
        owner = null;
        if (restore) target.status = previousStatus;
        updating = false;
    }
    function update() {
        if (updating) return;
        if (!active || suspended || !containment) { release(); return; }
        if (owner && owner !== containment) release();
        if (containment.status >= acceptingStatus) return;
        updating = true;
        if (!owned) { previousStatus = containment.status; owner = containment; owned = true; }
        containment.status = acceptingStatus;
        updating = false;
    }
    onActiveChanged: update()
    onSuspendedChanged: update()
    onContainmentChanged: update()
    Component.onCompleted: update()
    Component.onDestruction: release()
    property Connections statusWatcher: Connections {
        target: lease.active && !lease.suspended ? lease.containment : null
        function onStatusChanged() { lease.update(); }
    }
}
