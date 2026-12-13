import QtQuick
import QtQuick.Window
import QtWayland.Compositor
import QtWayland.Compositor.XdgShell

Item {
    id: pane
    required property var session
    readonly property bool ready: server.created
    readonly property bool focused: canvas.activeFocus
    signal activationRequested()
    clip:true
    function fit() { Qt.callLater(applyViewport) }
    function applyViewport() {
        if (!ready || !visible || width <= 32 || height <= 64) return
        const w = Math.round(width)
        const h = Math.round(height)
        session.configureOutput(screenOutput, w, h)
        for (let i = 0; i < clients.count; ++i) {
            const client = clients.itemAt(i)
            if (client) client.fitViewport(w, h)
        }
    }
    function focusClient() {
        for (let i = clients.count - 1; i >= 0; --i) {
            const client = clients.itemAt(i)
            if (client && client.visible && client.surface && client.surface.hasContent) {
                client.takeFocus()
                return
            }
        }
    }
    onWidthChanged:fit()
    onHeightChanged:fit()
    onVisibleChanged:if(visible)fit()
    onReadyChanged:if(ready && session)session.start()
    Component.onCompleted:applyViewport()
    ListModel {id:surfaces}
    Item {id:moveSink}
    FocusScope {
        id:canvas
        anchors.fill:parent
        Repeater {
            id: clients
            model:surfaces
            ShellSurfaceItem {
                id:clientView
                required property int index
                required property var model
                property size requestedSize: Qt.size(0, 0)
                function fitViewport(w, h) {
                    if (!model.toplevel || model.toplevel.parentToplevel) return
                    if (requestedSize.width === w && requestedSize.height === h) return
                    requestedSize = Qt.size(w, h)
                    pane.session.configureToplevel(model.toplevel, w, h)
                }
                function refit() {
                    requestedSize = Qt.size(0, 0)
                    pane.fit()
                }
                shellSurface:model.shellSurface
                output:screenOutput
                moveItem:moveSink
                focusOnClick:true
                inputEventsEnabled:pane.visible
                x:Math.max(0,(canvas.width-width)/2)
                y:Math.max(0,(canvas.height-height)/2)
                onActiveFocusChanged:if(activeFocus)pane.activationRequested()
                onSurfaceDestroyed:surfaces.remove(index)
                Connections {
                    target:clientView.model.toplevel
                    function onSetMinimized(){clientView.visible=true;clientView.refit();}
                    function onSetMaximized(){clientView.refit();}
                    function onUnsetMaximized(){clientView.refit();}
                    function onSetFullscreen(){clientView.refit();}
                    function onUnsetFullscreen(){clientView.refit();}
                    function onParentToplevelChanged(){clientView.refit();}
                }
                Component.onCompleted:if(surface && surface.hasContent)pane.session.surfaceReady()
                Connections {target:clientView.surface;function onHasContentChanged(){if(clientView.surface && clientView.surface.hasContent)pane.session.surfaceReady();}}
            }
        }
    }
    property WaylandCompositor compositor: WaylandCompositor {
        id:server
        socketName:pane.session.socketName
        retainedSelection:true
        XdgDecorationManagerV1 {preferredMode:XdgToplevel.ServerSideDecoration}
        WaylandOutput {
            id:screenOutput
            window:pane.Window.window
            sizeFollowsWindow:false
        }
        XdgShell {
            onToplevelCreated:(toplevel,xdgSurface)=>{
                surfaces.append({shellSurface:xdgSurface,toplevel:toplevel});
                pane.fit();
            }
        }
    }
}
