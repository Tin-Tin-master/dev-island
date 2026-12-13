import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as QQC2

ColumnLayout {
    id: picker
    required property var backend
    signal selected(var application)
    function focusSearch() { search.forceActiveFocus(); }
    readonly property var matches: {
        const query = search.text.trim().toLocaleLowerCase();
        return backend.applications.filter(app => !query
            || (app.name + " " + app.description + " " + app.desktopId).toLocaleLowerCase().includes(query));
    }
    spacing: 6
    RowLayout {
        Layout.fillWidth: true
        IslandTextField {
            id: search
            objectName: "installedAppSearchField"
            Layout.fillWidth: true
            placeholderText: "Search installed apps…"
            selectByMouse: true
            Accessible.name: "Search installed applications"
            onAccepted: if (picker.matches.length > 0) picker.selected(picker.matches[0])
        }
        IslandToolButton {
            text: "↻"
            enabled: !picker.backend.applicationsLoading
            Accessible.name: "Refresh installed applications"
            onClicked: picker.backend.refreshApplications()
        }
    }
    ListView {
        id: apps
        objectName: "installedApplicationList"
        Layout.fillWidth: true
        Layout.preferredHeight: 160
        clip: true
        model: picker.matches
        enabled: !picker.backend.applicationsLoading
        boundsBehavior: Flickable.StopAtBounds
        QQC2.ScrollBar.vertical: QQC2.ScrollBar {}
        delegate: QQC2.ItemDelegate {
            id: app
            required property var modelData
            objectName: "installed-app-" + modelData.desktopId
            width: ListView.view.width
            height: 40
            text: modelData.name
            icon.name: modelData.iconName
            icon.source: modelData.iconSource
            icon.width: 24
            icon.height: 24
            Accessible.role: Accessible.Button
            Accessible.name: modelData.name
            Accessible.onPressAction: if (app.enabled) picker.selected(app.modelData)
            onClicked: picker.selected(modelData)
            QQC2.ToolTip.visible: hovered
            QQC2.ToolTip.text: modelData.description || modelData.name
        }
        QQC2.Label {
            anchors.centerIn: parent
            visible: apps.count === 0
            text: picker.backend.applicationsLoading ? "Reading applications…" : "No matching applications"
            color: palette.placeholderText
        }
    }
    QQC2.Label {
        Layout.fillWidth: true
        text: picker.backend.applicationsStatus
        color: palette.placeholderText
        wrapMode: Text.Wrap
    }
}
