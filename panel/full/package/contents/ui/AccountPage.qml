import QtQuick
import QtQuick.Controls.Basic as Controls
import QtQuick.Layouts

Controls.Control {
    id: page
    required property var controller
    required property string service
    readonly property bool chat: service === "telegram"
    readonly property bool focused: input.activeFocus
    readonly property bool interacting: focused
    readonly property bool popupOpen: preview.visible
    signal activationRequested()
    signal accountReturned()
    property bool needsSetup: false
    signal serviceModeRequested(string page)
    property var path: []
    property var rows: []
    property string editId: ""
    property string original: ""
    property string savedDraft: ""
    function endEdit() {
        editId = ""
        original = ""
        input.text = savedDraft
        savedDraft = ""
    }
    property string cursor: ""
    property string operation: ""
    property string status: ""
    property string previewSource: ""
    property string search: ""
    property string messageSearch: ""
    property bool paging: false
    readonly property string target: path.length ? path[path.length - 1].id : ""
    background: null
    function request(op, more, value) {
        if (operation) return
        paging = more
        operation = op
        status = "Loading…"
        if (!controller.request(service, {op: op, target: op === "edit" ? editId : target, original: original, text: value, cursor: more ? cursor : ""})) {
            operation = ""
            status = "Another request is in progress. Refresh to retry."
        }
    }
    function refresh(more) {
        needsSetup = !controller.connected(service)
        if (needsSetup) {
            status = "Connect locally with scripts/connect-account " + service
            return
        }
        request(target ? "read" : "list", more, target ? (chat ? messageSearch : "") : search)
    }
    function navigate(next) {
        // Delegates can be reused as soon as the filter clears. Snapshot the
        // target before changing any input that can replace their model.
        const destination = next.map(row => ({id: String(row.id), label: String(row.label)}))
        if (editId) endEdit()
        messageSearch = ""
        if (chat) filterField.clear()
        path = destination
        rows = []
        cursor = ""
        input.clear()
        refresh(false)
    }
    function submit() {
        if (!input.text.trim() || operation) return
        if (editId) request("edit", false, input.text)
        else if (target) request("send", false, input.text)
        else { search = input.text; refresh(false) }
    }
    Component.onCompleted: refresh(false)
    Connections {
        target: page.controller
        function onSetupFinished(service, connected) {
            if (service !== page.service) return
            page.operation = ""
            page.accountReturned()
            if (connected) page.refresh(false)
            else page.status = "Account setup did not finish. Choose Connect to try again."
        }
        function onCompleted(service, result) {
            if (service !== page.service || !page.operation) return
            page.operation = ""
            if (result.error) {
                if (result.requiresSetup) page.needsSetup = true
                page.status = result.error
                return
            }
            if (result.image) { page.status = ""; page.previewSource = result.image; preview.open(); return }
            if (result.written) {
                if (page.editId) page.endEdit()
                else input.clear()
                page.refresh(false)
                return
            }
            const incoming = result.rows || []
            page.rows = page.paging ? (page.chat && page.target ? incoming.concat(page.rows) : page.rows.concat(incoming)) : incoming
            page.cursor = result.cursor || ""
            page.status = page.rows.length ? "" : (page.target ? "Empty" : page.chat ? "No chats" : "No matching shared pages")
            if (page.chat && page.target && !page.paging) Qt.callLater(() => list.positionViewAtEnd())
        }
    }
    Controls.Popup {
        id: preview
        objectName: "accountImagePreview"
        parent: page
        x: 0; y: 0; width: page.width; height: page.height
        modal: true
        focus: true
        onClosed: page.previewSource = ""
        onOpened: page.activationRequested()
        contentItem: ColumnLayout {
            IslandButton { text: "Back"; onClicked: preview.close() }
            Image {
                id: photo
                Layout.fillWidth: true; Layout.fillHeight: true
                fillMode: Image.PreserveAspectFit
                source: page.previewSource
                sourceSize.width: Math.max(1, Math.ceil(page.width))
                asynchronous: true
                cache: false
            }
            Controls.Label { visible: photo.status === Image.Error; text: "Preview unavailable. Refresh the page and try again." }
        }
    }
    onVisibleChanged: if (!visible) preview.close()
    contentItem: ColumnLayout {
        RowLayout {
            Layout.fillWidth: true
            IslandButton { text: "Back"; visible: page.path.length > 0; enabled: !page.operation; onClicked: page.navigate(page.path.slice(0, -1)) }
            Controls.Label {
                Layout.fillWidth: true
                elide: Text.ElideRight
                textFormat: Text.PlainText
                text: page.target ? page.path[page.path.length - 1].label : page.chat ? "Telegram chats" : "Notion pages"
            }
            IslandButton {
                text: "Connect"
                visible: page.needsSetup
                enabled: !page.operation
                onClicked: {
                    if (page.controller.startSetup(page.service)) {
                        page.operation = "connect"
                        page.status = "Complete account setup in Konsole."
                    }
                }
            }
            IslandButton { text: "Refresh"; enabled: !page.operation; onClicked: page.refresh(false) }
            IslandButton { text: "App"; onClicked: page.serviceModeRequested(page.service) }
        }
        RowLayout {
            visible: page.chat && !page.needsSetup
            Layout.fillWidth: true
            IslandTextField {
                id: filterField
                objectName: "accountSearch"
                Layout.fillWidth: true
                placeholderText: page.target ? qsTr("Search messages") : qsTr("Filter loaded chats")
                onAccepted: if (page.target && !page.operation) { page.messageSearch = text; page.refresh(false) }
            }
            IslandButton {
                visible: !!page.target
                text: qsTr("Search"); enabled: !page.operation
                onClicked: { page.messageSearch = filterField.text; page.refresh(false) }
            }
        }
        Controls.ScrollView {
            visible: !!page.status
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(statusLabel.implicitHeight, page.height / 4)
            contentWidth: availableWidth
            clip: true
            Controls.Label { id: statusLabel; width: parent.width; wrapMode: Text.WrapAnywhere; textFormat: Text.PlainText; text: page.status }
        }
        ListView {
            id: list
            objectName: "accountRows"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: page.chat && !page.target && filterField.text ? page.rows.filter(row => row.label.toLocaleLowerCase().includes(filterField.text.toLocaleLowerCase())) : page.rows
            Controls.ScrollBar.vertical: Controls.ScrollBar {}
            delegate: Controls.ItemDelegate {
                required property var modelData
                width: ListView.view.width
                enabled: !page.operation
                contentItem: RowLayout {
                    Controls.Label {
                        Layout.fillWidth: true; Layout.minimumWidth: 0
                        text: modelData.label; textFormat: Text.PlainText; wrapMode: Text.WrapAnywhere
                    }
                    IslandButton {
                        text: "Edit"; visible: !!modelData.editId; enabled: !page.editId
                        onClicked: {
                            page.savedDraft = input.text
                            page.editId = modelData.editId
                            page.original = modelData.original
                            input.text = page.original
                            page.activationRequested()
                            input.forceActiveFocus()
                        }
                    }
                }
                onClicked: {
                    if (modelData.image) { page.previewSource = modelData.image; preview.open() }
                    else if (modelData.photo) page.request("photo", false, modelData.photo)
                    else if (modelData.id) page.navigate(page.path.concat([modelData]))
                }
            }
        }
        IslandButton { visible: !!page.cursor; text: "Load more"; enabled: !page.operation; onClicked: page.refresh(true) }
        RowLayout {
            visible: !!page.target || !page.chat
            Layout.fillWidth: true
            IslandTextField {
                id: input
                objectName: "accountComposer"
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                readOnly: !!page.operation
                maximumLength: page.target ? (page.chat ? 4096 : 2000) : 200
                placeholderText: page.target ? page.chat ? "Message" : "Add a paragraph" : "Find a shared page"
                onPressed: page.activationRequested()
                onAccepted: page.submit()
            }
            IslandButton { text: "Cancel"; visible: !!page.editId; enabled: !page.operation; onClicked: page.endEdit() }
            IslandButton { text: page.editId ? "Save" : page.target ? page.chat ? "Send" : "Add" : "Find"; enabled: !page.operation && !!input.text.trim(); onClicked: page.submit() }
        }
    }
}
