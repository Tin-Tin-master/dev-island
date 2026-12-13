import QtQuick
import QtQuick.Controls.Basic as Controls
import QtQuick.Layouts

Rectangle {
    id: shelfView
    required property var shelf
    required property var colors
    property var selected: []
    property var actionUrls: []
    property bool imageActions: false
    function targets(url) { return selected.includes(url.toString()) ? selected : [url] }
    function select(url, checked) {
        const key = url.toString()
        if (checked && !selected.includes(key)) selected = selected.concat([key])
        if (!checked) selected = selected.filter(value => value !== key)
    }
    Connections {
        target: shelfView.shelf
        function onChanged() {
            const available = shelfView.shelf.entries.map(row => row.url.toString())
            shelfView.selected = shelfView.selected.filter(url => available.includes(url))
        }
    }
    signal closeRequested()
    objectName: "fileShelfView"
    color: colors.window
    border.color: colors.mid
    radius: 12
    implicitWidth: 310
    implicitHeight: Math.min(260, body.implicitHeight + 20)
    onVisibleChanged: if (visible && shelf) shelf.refresh()
    Component.onCompleted: if (visible && shelf) shelf.refresh()

    Controls.Menu {
        id:fileMenu
        Controls.MenuItem {text:qsTr("Show in file manager"); icon.name:"folder-open"; onTriggered:shelfView.shelf.reveal(shelfView.actionUrls)}
        Controls.MenuItem {text:qsTr("Copy path(s)"); icon.name:"edit-copy"; onTriggered:shelfView.shelf.copyPaths(shelfView.actionUrls)}
        Controls.MenuItem {
            visible:shelfView.imageActions
            height:visible?implicitHeight:0
            text:qsTr("Save PNG copy beside original")
            enabled:!shelfView.shelf.converting
            onTriggered:shelfView.shelf.convertImage(shelfView.actionUrls[0],"png")
        }
        Controls.MenuItem {
            visible:shelfView.imageActions
            height:visible?implicitHeight:0
            text:qsTr("Save JPEG copy beside original")
            enabled:!shelfView.shelf.converting
            onTriggered:shelfView.shelf.convertImage(shelfView.actionUrls[0],"jpeg")
        }
        Controls.MenuItem {text:qsTr("Send with KDE Connect…"); icon.name:"kdeconnect"; enabled:!!shelfView.shelf && shelfView.shelf.canShare; onTriggered:shelfView.shelf.share(shelfView.actionUrls)}
    }
    // Keep clicks and scrolling inside the shelf while the rest of the page remains usable.
    MouseArea { anchors.fill: parent }
    ColumnLayout {
        id: body
        anchors.fill: parent
        anchors.margins: 10
        spacing: 6
        RowLayout {
            Layout.fillWidth: true
            Controls.Label {
                text: qsTr("File shelf")
                color: shelfView.colors.text
                font.bold: true
                Layout.fillWidth: true
            }
            IslandToolButton {
                text: "×"
                Accessible.name: qsTr("Close file shelf")
                onClicked: shelfView.closeRequested()
            }
        }
        Controls.Label {
            visible: !shelfView.shelf || shelfView.shelf.entries.length === 0
            text: qsTr("Drop files here")
            color: shelfView.colors.placeholderText
        }
        ListView {
            id: list
            clip: true
            model: shelfView.shelf ? shelfView.shelf.entries : []
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: Math.min(contentHeight, 172)
            Controls.ScrollBar.vertical: Controls.ScrollBar {}
            delegate: RowLayout {
                id: row
                required property var modelData
                width: list.width - (list.contentHeight > list.height ? 12 : 0)
                height: 39
                Controls.CheckBox {
                    visible:list.count > 1
                    checked:shelfView.selected.includes(row.modelData.url.toString())
                    Accessible.name:qsTr("Select %1").arg(row.modelData.name)
                    onToggled:shelfView.select(row.modelData.url,checked)
                }
                Controls.Label {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.fillHeight: true
                    text: row.modelData.name
                    textFormat: Text.PlainText
                    elide: Text.ElideMiddle
                    verticalAlignment: Text.AlignVCenter
                    color: shelfView.colors.text
                    Accessible.name: qsTr("Drag file %1").arg(text)
                    MouseArea {
                        id: grip
                        anchors.fill: parent
                        cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                        preventStealing: true
                        property point start
                        property bool started: false
                        onPressed: mouse => { start = Qt.point(mouse.x, mouse.y); started = false }
                        onPositionChanged: mouse => {
                            if (!pressed || started) return
                            if (Math.hypot(mouse.x - start.x, mouse.y - start.y) >= Qt.styleHints.startDragDistance) {
                                started = true
                                shelfView.shelf.dragFiles(shelfView.targets(row.modelData.url), grip)
                            }
                        }
                    }
                }
                IslandToolButton {
                    id: options
                    icon.name: "application-menu"
                    Accessible.name: qsTr("File actions for %1").arg(row.modelData.name)
                    onClicked: {
                        shelfView.actionUrls = shelfView.targets(row.modelData.url)
                        shelfView.imageActions = shelfView.actionUrls.length === 1 && shelfView.shelf.isConvertibleImage(shelfView.actionUrls[0])
                        fileMenu.popup(options)
                    }
                }
                IslandToolButton {
                    icon.name: "list-remove"
                    Accessible.name: qsTr("Remove %1 from shelf").arg(row.modelData.name)
                    onClicked: shelfView.shelf.forget(row.modelData.url)
                }
            }
        }
        Controls.Label {
            visible: !!text
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: shelfView.shelf ? shelfView.shelf.error || shelfView.shelf.conversionNote || "" : ""
            color: shelfView.colors.text
        }
    }
}
