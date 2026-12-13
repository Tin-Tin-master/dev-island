import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as QQC2

ColumnLayout {
    id: manager
    required property var backend
    property string selectedGroup: "General"
    property var members: []
    property bool confirmingRemoval: false
    readonly property bool popupOpen: selector.popup.visible
    signal closed()
    signal groupRenamed(string previousName, string newName)
    signal groupRemoved(string name)
    spacing: 10

    function begin(name) {
        selectedGroup = backend.groups.indexOf(name) >= 0 ? name : "General";
        members = backend.entries.filter(entry => (entry.group || "General") === selectedGroup).map(entry => entry.id);
        nameField.text = selectedGroup;
        confirmingRemoval = false;
        selector.currentIndex = backend.groups.indexOf(selectedGroup);
    }
    QQC2.Label { text: "Manage groups"; font.bold: true; color: palette.text }
    QQC2.Label {
        Layout.fillWidth: true
        text: "Create a group by entering its name in a shortcut's Group field. Empty groups disappear from the list."
        color: palette.placeholderText
        wrapMode: Text.Wrap
    }
    IslandComboBox {
        id: selector
        objectName: "managedGroupSelector"
        Layout.fillWidth: true
        model: manager.backend.groups
        popup.height: Math.min(180, popup.contentItem.implicitHeight)
        Accessible.name: "Group to manage"
        onActivated: manager.begin(currentText)
    }
    QQC2.Label {
        Layout.fillWidth: true
        text: manager.selectedGroup + " · " + manager.members.length + " shortcuts"
        color: palette.placeholderText
        elide: Text.ElideRight
    }
    QQC2.Label {
        visible: manager.selectedGroup === "General"
        Layout.fillWidth: true
        text: "General is the default group. Use Edit on a shortcut to assign it to another group."
        color: palette.placeholderText
        wrapMode: Text.Wrap
    }
    IslandTextField {
        id: nameField
        objectName: "renameGroupField"
        Layout.fillWidth: true
        selectByMouse: true
        maximumLength: 48
        enabled: manager.selectedGroup !== "General"
        Accessible.name: "New group name"
    }
    RowLayout {
        Layout.fillWidth: true
        IslandButton {
            objectName: "renameGroupButton"
            text: "Rename"
            enabled: manager.backend.canEdit && manager.selectedGroup !== "General" && nameField.text.trim().length > 0
            onClicked: {
                const previous = manager.selectedGroup;
                const replacement = nameField.text.trim();
                if (manager.backend.renameGroup(previous, replacement, manager.members)) {
                    manager.begin(replacement);
                    manager.groupRenamed(previous, replacement);
                }
            }
        }
        IslandButton {
            objectName: "removeGroupButton"
            text: "Remove group"
            enabled: manager.backend.canEdit && manager.selectedGroup !== "General"
            onClicked: manager.confirmingRemoval = true
        }
        Item { Layout.fillWidth: true }
    }
    QQC2.Label {
        visible: manager.confirmingRemoval
        Layout.fillWidth: true
        text: "Move all " + manager.members.length + " shortcuts from “" + manager.selectedGroup + "” to General?"
        color: palette.text
        wrapMode: Text.Wrap
    }
    RowLayout {
        visible: manager.confirmingRemoval
        IslandButton { text: "Cancel"; onClicked: manager.confirmingRemoval = false }
        IslandButton {
            objectName: "confirmRemoveGroupButton"
            text: "Move to General"
            onClicked: {
                const previous = manager.selectedGroup;
                if (manager.backend.removeGroup(previous, manager.members)) {
                    manager.begin("General"); manager.groupRemoved(previous);
                }
            }
        }
    }
    IslandButton { objectName: "closeGroupsButton"; text: "Done"; onClicked: manager.closed() }
}
