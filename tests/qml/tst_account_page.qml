import QtQuick
import QtTest
import "../../panel/full/package/contents/ui" as Island

TestCase {
    id: scene
    name: "AccountPage"
    width: 440; height: 320; visible: true
    when: windowShown
    QtObject {
        id: backend
        property bool authorized: false
        property var last: ({})
        signal setupFinished(string service, bool connected)
        signal completed(string service, var result)
        function connected(service) { return authorized }
        function request(service, args) { last = args; return true }
    }
    Component {
        id: component
        Island.AccountPage { anchors.fill: parent; controller: backend; service: "telegram" }
    }
    function test_filterLoadedChatsAndSearchWithinConversationPreserveDraft() {
        backend.authorized = true
        const page = createTemporaryObject(component, scene)
        backend.completed("telegram", {rows:[{id:"7",label:"First"}, {id:"8",label:"Second"}]})
        const filter = findChild(page, "accountSearch")
        const list = findChild(page, "accountRows")
        filter.text = "sEco"
        tryCompare(list, "count", 1)
        compare(list.model[0].id, "8")
        page.navigate([list.model[0]])
        backend.completed("telegram", {rows:[]})
        const composer = findChild(page, "accountComposer")
        composer.text = "unfinished"
        filter.text = "marker"
        filter.accepted()
        compare(backend.last.op, "read")
        compare(backend.last.target, "8")
        compare(backend.last.text, "marker")
        backend.completed("telegram", {rows:[],cursor:"45"})
        page.refresh(true)
        compare(backend.last.cursor, "45")
        compare(backend.last.text, "marker")
        compare(composer.text, "unfinished")
    }
    function test_accountStatesKeepSizeAndDraft() {
        backend.authorized = false
        const page = createTemporaryObject(component, scene)
        verify(page)
        verify(page.status.includes("connect-account"))
        backend.authorized = true
        backend.setupFinished("telegram", true)
        compare(backend.last.op, "list")
        backend.completed("telegram", {rows: []})
        compare(page.status, "No chats")
        page.navigate([{id: "42", label: "Fixture"}])
        compare(backend.last.op, "read")
        backend.completed("telegram", {rows: [{id: "", label: "Long message ".repeat(1500)}]})
        const input = findChild(page, "accountComposer")
        input.text = "draft"
        page.submit()
        compare(backend.last.target, "42")
        compare(backend.last.text, "draft")
        backend.completed("telegram", {error: "Network unavailable"})
        compare(input.text, "draft")
        compare(page.status, "Network unavailable")
        page.submit()
        backend.completed("telegram", {written: true})
        compare(input.text, "")
        compare(backend.last.op, "read")
        backend.completed("telegram", {rows: [{id: "", label: "draft"}]})
        page.previewSource = Qt.resolvedUrl("../../preview/main-menu.png")
        const preview = findChild(page, "accountImagePreview")
        preview.open()
        tryCompare(preview, "visible", true)
        compare(preview.width, page.width)
        compare(preview.height, page.height)
        compare(page.width, 440)
        compare(page.height, 320)
        preview.close()
    }
}
