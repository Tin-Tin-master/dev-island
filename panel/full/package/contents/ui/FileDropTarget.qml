import QtQuick

DropArea {
    id: target
    required property var shelf
    signal shelfRequested()
    keys: ["text/uri-list"]
    function accepts(event) {
        return shelf && event.hasUrls && (event.supportedActions & Qt.CopyAction)
            && !event.formats.includes("application/x-dev-island-shelf")
            && event.urls.some(url => /^file:\/\/\//i.test(url.toString()))
    }
    onEntered: event => {
        event.accepted = accepts(event)
        if (event.accepted) {
            event.accept(Qt.CopyAction)
            shelfRequested()
        }
    }
    onDropped: event => {
        if (accepts(event) && shelf.add(event.urls)) event.accept(Qt.CopyAction)
        else event.accepted = false
    }
}
