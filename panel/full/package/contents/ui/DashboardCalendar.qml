import QtQuick
import QtQuick.Controls.Basic as Controls
import QtQuick.Layouts
import DevIslandFeaturesV0350 1.0

ColumnLayout {
    id: calendar
    required property var controls
    required property var preferences
    required property var panelTools
    required property var colorSet
    readonly property string sourcePath: preferences.values.calendarAgendaFile || ""
    property bool agendaView: sourcePath.length > 0
    property bool ready: false
    property string saveError: ""
    function refreshAgenda() { if (ready) agenda.load(sourcePath, selected) }
    function useFile(path) {
        const before = preferences.values
        if (!preferences.save(Object.assign({}, before, {calendarAgendaFile:path}), before)) {
            saveError = preferences.status
            return
        }
        saveError = ""
        agendaView = !!path
    }
    CalendarAgenda { id: agenda; objectName: "localCalendarAgenda" }
    IslandFilePicker {
        id: filePicker
        title: qsTr("Choose a local iCalendar file")
        colorSet: calendar.colorSet
        nameFilters: ["*.ics", "*.ICS"]
        initialDirectory: calendar.sourcePath.slice(0,calendar.sourcePath.lastIndexOf("/"))
        onChosen: files => {if (files.length) calendar.useFile(files[0])}
    }
    Component.onCompleted: {ready=true;refreshAgenda()}
    onSourcePathChanged: refreshAgenda()
    onSelectedChanged: refreshAgenda()
    RowLayout {
        Layout.fillWidth:true
        IslandButton {text:qsTr("Month"); checkable:true;checked:!calendar.agendaView;onClicked:calendar.agendaView=false}
        IslandButton {text:qsTr("Upcoming");checkable:true;checked:calendar.agendaView;onClicked:calendar.agendaView=true}
        Item {Layout.fillWidth:true}
        IslandToolButton {visible:agenda.supported;icon.name:"document-open";Accessible.name:qsTr("Choose calendar file");onClicked:filePicker.open()}
        IslandToolButton {visible:!!calendar.sourcePath;icon.name:"view-refresh";Accessible.name:qsTr("Reload calendar");onClicked:calendar.refreshAgenda()}
    }
    property date selected: new Date()
    property date monthStart: new Date(selected.getFullYear(), selected.getMonth(), 1)
    function moveMonth(delta) { monthStart = new Date(monthStart.getFullYear(), monthStart.getMonth() + delta, 1) }
    RowLayout {
        visible:!calendar.agendaView
        Layout.fillWidth: true
        IslandToolButton { icon.name: "go-previous"; Accessible.name: qsTr("Previous month"); onClicked: calendar.moveMonth(-1) }
        Controls.Label { text: calendar.monthStart.toLocaleDateString(Qt.locale(), "MMMM yyyy"); font.bold: true; Layout.fillWidth: true; horizontalAlignment: Text.AlignHCenter }
        IslandToolButton { icon.name: "go-next"; Accessible.name: qsTr("Next month"); onClicked: calendar.moveMonth(1) }
    }
    Controls.DayOfWeekRow {visible:!calendar.agendaView; Layout.fillWidth: true; locale: Qt.locale() }
    Controls.MonthGrid {
        id: days
        visible:!calendar.agendaView
        Layout.fillWidth: true
        Layout.fillHeight: true
        month: calendar.monthStart.getMonth()
        year: calendar.monthStart.getFullYear()
        locale: Qt.locale()
        delegate: Rectangle {
            required property var model
            readonly property bool selected: model.date.toDateString() === calendar.selected.toDateString()
            radius: 5
            color: selected ? calendar.colorSet.highlight : "transparent"
            Controls.Label {
                anchors.centerIn: parent
                text: parent.model.day
                font.bold: parent.model.today
                color: parent.selected ? palette.highlightedText : parent.model.month === days.month ? calendar.colorSet.text : calendar.colorSet.placeholderText
            }
        }
        onClicked: date => { calendar.selected = date; calendar.monthStart = new Date(date.getFullYear(), date.getMonth(), 1) }
    }
    ColumnLayout {
        visible:calendar.agendaView
        Layout.fillHeight:true
        Layout.fillWidth:true
        RowLayout {
            Layout.fillWidth:true
            Controls.Label {text:qsTr("Seven days from %1").arg(Qt.formatDate(calendar.selected,"ddd, d MMM"));Layout.fillWidth:true;font.bold:true;wrapMode:Text.Wrap}
            IslandToolButton {visible:!!calendar.sourcePath;icon.name:"list-remove";Accessible.name:qsTr("Disconnect calendar file");onClicked:calendar.useFile("")}
        }
        Controls.Label {
            text:calendar.saveError || (agenda.loading ? qsTr("Loading calendar…") : agenda.status || (!calendar.sourcePath ? qsTr("Choose a local .ics file to see your events.") : ""))
            visible:!!text;Layout.fillWidth:true;wrapMode:Text.Wrap;color:calendar.colorSet.placeholderText;textFormat:Text.PlainText
        }
        ListView {
            model:agenda.entries
            Layout.fillWidth:true;Layout.fillHeight:true
            clip:true;spacing:4
            Controls.ScrollBar.vertical:Controls.ScrollBar {}
            delegate: RowLayout {
                required property int index
                required property var modelData
                width:ListView.view.width-10
                ColumnLayout {
                    Layout.fillWidth:true;Layout.minimumWidth:0;spacing:2
                    Controls.Label {
                        Layout.fillWidth:true;elide:Text.ElideRight;textFormat:Text.PlainText
                        text:modelData.title || qsTr("Untitled event");color:calendar.colorSet.text
                    }
                    Controls.Label {
                        Layout.fillWidth:true;elide:Text.ElideRight
                        text:modelData.allDay ? qsTr("%1 · All day").arg(Qt.formatDate(modelData.day,"ddd, d MMM"))
                            : Qt.formatDateTime(modelData.starts,"ddd, d MMM · "+(calendar.preferences.values.mainClock24Hour === false ? "h:mm AP" : "HH:mm"))
                        color:calendar.colorSet.placeholderText
                    }
                }
                IslandButton {
                    visible:!!modelData.host;text:qsTr("Join")
                    Accessible.name:qsTr("Join meeting on %1").arg(modelData.host)
                    Controls.ToolTip.visible:hovered;Controls.ToolTip.text:modelData.host
                    onClicked:agenda.join(index)
                }
            }
        }
    }
    RowLayout {
        Layout.fillWidth: true
        IslandButton { text: qsTr("Today"); onClicked: { calendar.selected = new Date(); calendar.monthStart = new Date(calendar.selected.getFullYear(), calendar.selected.getMonth(), 1) } }
        Item { Layout.fillWidth: true }
        IslandButton { text: qsTr("Open agenda"); icon.name: "view-calendar-agenda"; onClicked: {
            const nativeClock = calendar.panelTools.items.find(row => row.plugin === "org.kde.plasma.digitalclock" && row.canActivate)
            if (!nativeClock || !calendar.panelTools.activate(nativeClock.id)) calendar.controls.showAgenda()
        } }
    }
    Controls.Label { visible: !!text; text: calendar.controls.status; wrapMode: Text.Wrap; Layout.fillWidth: true }
}
