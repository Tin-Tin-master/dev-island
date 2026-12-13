import QtQuick
import QtQuick.Layouts
import QtQuick.Controls.Basic as C

C.Control {
    id: tools
    required property var store
    required property var colorSet
    signal closeRequested()
    property double now: Date.now()
    property string originalNote: ""
    function loadNote() {
        originalNote = store.note
        note.text = originalNote
    }
    function duration(ms) {
        const sec = Math.max(0, Math.floor(ms / 1000))
        return Math.floor(sec / 3600) + ":" + String(Math.floor(sec / 60) % 60).padStart(2, "0") + ":" + String(sec % 60).padStart(2, "0")
    }
    function submitTask(minutes, name) {
        if (store.add(name, minutes)) title.clear()
        now = Date.now()
    }
    Component.onCompleted: { store.refresh(); loadNote() }
    Timer {
        interval: 1000
        running: tools.visible && ((mode.currentIndex === 1 && tools.store.started > 0)
            || (mode.currentIndex === 0 && tools.store.tasks.some(entry => entry.due > tools.now)))
        repeat: true
        onTriggered: tools.now = Date.now()
    }
    contentItem: ColumnLayout {
        spacing: 6
        RowLayout {
            Layout.fillWidth: true
            C.ComboBox {
                id: mode
                objectName: "utilityMode"
                Layout.fillWidth: true
                model: [qsTr("Tasks & reminders"), qsTr("Stopwatch"), qsTr("Notes"), qsTr("Weather & colour")]
            }
            C.ToolButton { text: "×"; Accessible.name: qsTr("Close tools"); onClicked: tools.closeRequested() }
        }
        ColumnLayout {
            visible: mode.currentIndex === 0
            Layout.fillWidth: true
            RowLayout {
                C.TextField { id: title; objectName: "taskTitle"; placeholderText: qsTr("Task or reminder"); Layout.fillWidth: true; Layout.minimumWidth: 0; maximumLength: 500; onAccepted: if (text.trim()) tools.submitTask(minutes.value, text) }
                C.Button { text: qsTr("Add"); enabled: !!title.text.trim(); onClicked: tools.submitTask(minutes.value, title.text) }
            }
            RowLayout {
                C.Label { text: qsTr("Reminder in minutes"); Layout.fillWidth: true; wrapMode: Text.Wrap }
                C.SpinBox { id: minutes; from: 0; to: 10080; editable: true; Accessible.name: qsTr("Minutes until reminder, zero for a task") }
            }
            RowLayout {
                Repeater {
                    model: [{label:qsTr("Focus · 25 min"), time:25, task:qsTr("Focus session complete")}, {label:qsTr("Break · 5 min"), time:5, task:qsTr("Break complete")}]
                    C.Button { required property var modelData; text: modelData.label; Layout.fillWidth: true; onClicked: tools.store.add(modelData.task, modelData.time) }
                }
            }
        }
        ListView {
            id: tasks
            visible: mode.currentIndex === 0
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: tools.store.tasks
            C.ScrollBar.vertical: C.ScrollBar {}
            delegate: RowLayout {
                id: row
                required property var modelData
                width: tasks.width - 12
                C.Label {
                    text: row.modelData.title; textFormat: Text.PlainText; wrapMode: Text.WrapAnywhere
                    Layout.fillWidth: true; Layout.minimumWidth: 0
                }
                C.Label {
                    visible: row.modelData.due > 0
                    text: row.modelData.notified ? qsTr("Due") : tools.duration(row.modelData.due - tools.now)
                }
                C.ToolButton {
                    icon.name: "dialog-ok-apply"; Accessible.name: qsTr("Complete task")
                    onClicked: tools.store.finish(row.modelData.id)
                }
            }
        }
        ColumnLayout {
            visible: mode.currentIndex === 1
            Layout.fillWidth: true; Layout.fillHeight: true
            C.Label {
                Layout.alignment: Qt.AlignCenter; font.pixelSize: 28
                text: tools.duration(tools.store.elapsed + (tools.store.started > 0 ? Math.max(0, tools.now - tools.store.started) : 0))
            }
            RowLayout {
                Layout.alignment: Qt.AlignHCenter
                C.Button { text: tools.store.started ? qsTr("Pause") : qsTr("Start"); onClicked: { tools.now = Date.now(); tools.store.stopwatch(tools.store.started ? "pause" : "start") } }
                C.Button { text: qsTr("Reset"); onClicked: tools.store.stopwatch("reset") }
            }
        }
        C.ScrollView {
            visible: mode.currentIndex === 2
            Layout.fillWidth: true; Layout.fillHeight: true
            C.TextArea { id: note; objectName: "utilityNote"; placeholderText: qsTr("Write a note"); wrapMode: TextEdit.Wrap; textFormat: TextEdit.PlainText; selectByMouse: true }
        }
        RowLayout {
            visible: mode.currentIndex === 2
            C.Button {
                text: qsTr("Save note"); enabled: note.text !== tools.originalNote
                onClicked: if (tools.store.saveNote(note.text, tools.originalNote)) tools.loadNote()
            }
            C.Button { text: qsTr("Reload saved note"); onClicked: { tools.store.refresh(); tools.loadNote() } }
        }
        Loader {
            active: mode.currentIndex === 3
            visible: active
            Layout.fillWidth: true; Layout.fillHeight: true
            source: active ? "DashboardExtras.qml" : ""
        }
        C.Label { visible: !!text; text: tools.store.status; Layout.fillWidth: true; textFormat: Text.PlainText; wrapMode: Text.Wrap }
    }
}
