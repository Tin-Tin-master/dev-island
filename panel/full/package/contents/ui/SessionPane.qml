import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as QQC2

ColumnLayout {
    id: page
    required property var controller
    required property var modeState
    property int selectedPanel: -1
    property int pendingRemoval: -1
    readonly property bool popupOpen: panelChoice.popup.visible
    spacing: 8
    function updateSelection() {
        if (!controller.panels.some(panel => panel.id === selectedPanel))
            selectedPanel = controller.panels.length ? controller.panels[0].id : -1;
        pendingRemoval = -1;
    }
    Connections { target: page.controller; function onChanged() { page.updateSelection(); } }
    Component.onCompleted: { updateSelection(); controller.refresh(); }
    QQC2.Label { text: "Modes & startup"; font.bold: true }
    QQC2.Label {
        Layout.fillWidth: true
        text: "Expanded interface: " + (page.modeState.mode === "panel" ? "Panel " + page.modeState.panelId : "Floating") + ". The panel return button stays available."
        color: palette.placeholderText; wrapMode: Text.Wrap
    }
    IslandButton {
        objectName: "openFloatingButton"
        text: page.controller.panelContext ? "Switch to Floating" : "Floating selected"
        enabled: page.controller.available && !page.controller.busy && page.controller.panelContext
        onClicked: page.controller.openFloating()
    }
    QQC2.Label { text: "Native top panel"; font.bold: true; Layout.topMargin: 8 }
    RowLayout {
        Layout.fillWidth: true
        IslandComboBox {
            id: panelChoice; objectName: "sessionPanelChoice"
            Layout.fillWidth: true
            model: page.controller.panels
            textRole: "name"
            currentIndex: page.controller.panels.findIndex(panel => panel.id === page.selectedPanel)
            enabled: !page.controller.busy
            Accessible.name: "Native top panel for Island"
            onActivated: { page.selectedPanel = model[currentIndex].id; page.pendingRemoval = -1; }
        }
        IslandButton {
            objectName: "refreshSessionButton"; text: "Refresh"
            enabled: !page.controller.busy
            onClicked: page.controller.refresh()
        }
    }
    RowLayout {
        IslandButton {
            objectName: "enablePanelButton"; text: "Switch to Panel"
            enabled: page.controller.available && page.controller.panelsAllowed && !page.controller.busy && page.selectedPanel > 0
            onClicked: page.controller.changePanel(page.selectedPanel, true)
        }
        IslandButton {
            objectName: "removePanelButton"; text: "Remove Island from panel"
            enabled: page.controller.available && page.controller.panelsAllowed && !page.controller.busy
                && !page.controller.panelContext && page.selectedPanel > 0
            onClicked: page.pendingRemoval = page.selectedPanel
        }
    }
    QQC2.Label {
        Layout.fillWidth: true
        text: page.controller.panelContext
            ? "To remove the panel Island, open Floating and use this page there. Your control window stays open."
            : "Switch to Panel hides Floating. Floating releases the expanded panel layout; the compact panel button remains available. Native widgets stay in place."
        color: palette.placeholderText; wrapMode: Text.Wrap
    }
    RowLayout {
        visible: page.pendingRemoval > 0
        Layout.fillWidth: true
        QQC2.Label { text: "Remove Island from panel " + page.pendingRemoval + "?"; Layout.fillWidth: true; wrapMode: Text.Wrap }
        IslandButton { text: "Cancel"; enabled: !page.controller.busy; onClicked: page.pendingRemoval = -1 }
        IslandButton {
            objectName: "confirmRemovePanelButton"; text: "Remove"; enabled: !page.controller.busy
            onClicked: { const id = page.pendingRemoval; page.pendingRemoval = -1; page.controller.changePanel(id, false); }
        }
    }
    QQC2.Label { text: "Start Island on login"; font.bold: true; Layout.topMargin: 8 }
    QQC2.Label {
        objectName: "startupStateLabel"
        Layout.fillWidth: true
        text: !page.controller.autostartEditable ? "Existing startup entry is customized or unavailable; it is preserved."
            : page.controller.autostartEnabled ? "Enabled · Dev Island " + page.controller.autostartVersion : "Disabled"
        wrapMode: Text.Wrap
    }
    RowLayout {
        IslandButton {
            objectName: "enableStartupButton"
            text: page.controller.autostartEnabled ? "Use this version on login" : "Enable on login"
            enabled: page.controller.available && page.controller.autostartEditable && !page.controller.busy
            onClicked: page.controller.setAutostart(true)
        }
        IslandButton {
            objectName: "disableStartupButton"; text: "Disable"
            enabled: page.controller.autostartEnabled && page.controller.autostartEditable && !page.controller.busy
            onClicked: page.controller.setAutostart(false)
        }
    }
    QQC2.Label {
        Layout.fillWidth: true
        text: "Login uses the selected mode. Plasma restores the integrated panel. Update older startup entries with Use this version on login."
        color: palette.placeholderText; wrapMode: Text.Wrap
    }
    QQC2.BusyIndicator { running: page.controller.busy; visible: running; implicitWidth: 28; implicitHeight: 28 }
    QQC2.Label {
        objectName: "sessionStatusLabel"
        Layout.fillWidth: true
        text: page.controller.status
        wrapMode: Text.Wrap
    }
    QQC2.Label { Layout.fillWidth: true; text: page.modeState.status; visible: text.length>0; wrapMode: Text.Wrap }
}
