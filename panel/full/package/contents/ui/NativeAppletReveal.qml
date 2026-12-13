import QtQuick
import QtQuick.Layouts

// Native applets appear together when their final geometry is ready.
// Do not write their opacity: Plasma and other widgets own those bindings.
QtObject {
    id: entry
    required property var modelData
    required property var panelHost
    readonly property bool valid: modelData && modelData.isAppletContainer === true
    property Binding nativeHeight: Binding {
        target: entry.valid ? entry.modelData : null
        property: "availHeight"
        value: entry.valid ? Math.max(1,entry.panelHost.nativeBarHeight-entry.modelData.Layout.topMargin-entry.modelData.Layout.bottomMargin) : 0
        when: entry.valid && entry.panelHost.layoutLeaseActive
        restoreMode: Binding.RestoreBindingOrValue
    }
}
