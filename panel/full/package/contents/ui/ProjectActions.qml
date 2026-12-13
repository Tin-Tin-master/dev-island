import QtQuick
import QtQuick.Controls.Basic as QQC2

Flow {
    id: actions
    required property var entry
    property var utilities: null
    property string summary: ""
    property bool querying: false
    onEntryChanged: { summary = ""; querying = false }
    Connections {
        target: actions.utilities
        function onGitSummary(folder, result) {
            if (actions.entry && actions.entry.target === folder) { actions.querying = false; actions.summary = result }
        }
    }
    signal requested(string action)
    spacing: 5
    readonly property var choices: [
        {key: "folder", label: "Folder", configured: true},
        {key: "ide", label: "IDE", configured: !!(entry.project && entry.project.ide)},
        {key: "terminal", label: "Terminal", configured: !!(entry.project && entry.project.terminal)},
        {key: "repository", label: "Repo", configured: !!(entry.project && entry.project.repositoryUrl)},
        {key: "notes", label: "Notes", configured: !!(entry.project && entry.project.notesUrl)}
    ]
    Repeater {
        model: actions.choices
        delegate: IslandButton {
            required property var modelData
            objectName: "project-" + actions.entry.id + "-" + modelData.key
            implicitHeight: 30
            implicitWidth: Math.max(60, implicitContentWidth + leftPadding + rightPadding)
            text: modelData.label
            enabled: modelData.configured
            Accessible.name: "Open " + modelData.label + " for " + actions.entry.label
            onClicked: actions.requested(modelData.key)
        }
    }
    IslandButton {
        objectName: "project-" + actions.entry.id + "-git-status"
        text: qsTr("Git status")
        implicitHeight: 30
        enabled: !actions.querying && !!actions.utilities
        onClicked: {
            actions.querying = true
            actions.summary = qsTr("Reading Git status…")
            actions.utilities.inspectGit(actions.entry.target)
        }
    }
    QQC2.Label {
        visible: !!text
        width: actions.width
        text: actions.summary
        textFormat: Text.PlainText
        wrapMode: Text.WrapAnywhere
    }
}
