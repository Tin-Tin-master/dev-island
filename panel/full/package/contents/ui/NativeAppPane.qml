import QtQuick
import QtQuick.Window
import QtQuick.Layouts
import QtQuick.Controls.Basic as QQC2

QQC2.Control {
    id: pane
    required property var session
    required property var sessionActions
    property var assistantController: null
    property string sectionId: ""
    property int headerTrim: 0
    property var resourceSettings: ({})
    readonly property bool pageActive: visible && enabled
    readonly property bool accountWindowOpen: !!session && "accountWindowOpen" in session && session.accountWindowOpen
    readonly property bool accountWindowBusy: !!session && "accountWindowBusy" in session && session.accountWindowBusy
    readonly property bool accountWindowSupported: !!session && "accountWindowSupported" in session && session.accountWindowSupported
    readonly property bool externalAccountWindow: accountWindowOpen && !accountWindowBusy && !session.running
    readonly property bool focused: !!host.item && host.item.focused && (!accountWindowOpen || session.running)
    readonly property bool interacting: visible && focused && (!Window.window || Window.window.active)
    readonly property bool popupOpen: options.visible || diagnostics.visible
    readonly property string builtInApp: {
        if (session.service === "telegram" || session.service === "telegram-web") return "telegram"
        if (session.service === "notion" || session.service === "notion-web") return "notion"
        return ""
    }
    readonly property bool webAvailable: !!builtInApp && !!sessionActions && sessionActions.webSupported
    readonly property bool canSwitchDisplay: !!session && "x11Supported" in session && session.x11Supported
    readonly property bool waitingForClient: session.supported && !session.attached && !accountWindowOpen
        && (session.running || !autoAttempted || host.status === Loader.Loading)
    property bool openOnVisit: true
    property bool waitingForOpen: false
    property bool autoAttempted: false
    property var inputStatus: ({})
    property Item focusOrigin: null
    signal activationRequested()
    signal accountWindowShown()
    signal accountReturned()
    signal serviceModeRequested(string page)
    padding: 0
    background: null

    function refreshInputStatus() {
        inputStatus = host.item && host.item.inputDiagnostics ? host.item.inputDiagnostics() : ({ available: false })
        diagnostics.open()
    }
    function requestClientFocus(origin) {
        if (!visible || !enabled || !origin || !pane.Window.window || pane.Window.window.activeFocusItem !== origin
            || popupOpen || accountWindowOpen) return
        focusOrigin = origin
        focusIfReady()
    }
    function focusIfReady() {
        if (!focusOrigin || !session.attached || !host.item) return
        const focusClient = visible && enabled && pane.Window.window && pane.Window.window.active
            && pane.Window.window.activeFocusItem === focusOrigin
            && !accountWindowOpen && !accountWindowBusy && !popupOpen
        focusOrigin = null
        if (focusClient) host.item.focusClient()
    }
    function queueAutoStart() {
        if (!pageActive || autoAttempted || accountWindowOpen || accountWindowBusy) return
        if (session.running) {
            // This visit already has a client. Mark it before Notion refreshes
            // its link handler, which can synchronously emit changed().
            autoAttempted = true
            if (session.service === "notion" && session.activateLinks) session.activateLinks()
        } else if (session.supported) {
            if (!openOnVisit) {
                autoAttempted = true
                waitingForOpen = true
                if (session.checkRenderer && !session.checkRenderer(pane.Window.window)) waitingForOpen = false
                return
            }
            autoStart.restart()
        }
    }
    function startNative() {
        if (session.running && host.active) return
        waitingForOpen = false
        if (!pageActive || accountWindowOpen || accountWindowBusy) return
        autoAttempted = true
        if (session.setAppearance) {
            const background = pane.palette.window
            session.setAppearance(resourceSettings.theme || "system", background.r + background.g + background.b <= 1.5)
        }
        if (session.configureResources)
            session.configureResources(resourceSettings.webGraphicsMode || "system", resourceSettings.webMemoryMode || "balanced")
        if (!session.prepare(pane.Window.window)) return
        if (host.item) host.item.start()
        else {
            host.setSource("NativeRasterHost.qml", {session: session, topInset: Qt.binding(() => pane.headerTrim)})
            host.active = true
        }
    }
    function stopNative() {
        autoStart.stop()
        autoAttempted = true
        session.stop()
    }
    onPageActiveChanged: {
        if (pageActive) queueAutoStart()
        else {
            focusOrigin = null
            autoStart.stop()
            autoAttempted = false
            options.close()
            diagnostics.close()
        }
    }
    onExternalAccountWindowChanged: if (externalAccountWindow) accountWindowShown()
    onAccountWindowOpenChanged: if (accountWindowOpen) focusOrigin = null
    onPopupOpenChanged: if (popupOpen) focusOrigin = null
    Component.onCompleted: queueAutoStart()
    Connections {
        target: pane.focusOrigin ? pane.Window.window : null
        function onActiveFocusItemChanged() {
            if (!pane.Window.window || pane.Window.window.activeFocusItem !== pane.focusOrigin) pane.focusOrigin = null
        }
        function onActiveChanged() { if (!pane.Window.window || !pane.Window.window.active) pane.focusOrigin = null }
    }
    Connections {
        target: pane.session
        ignoreUnknownSignals: true
        function onChanged() {
            if (pane.pageActive && !pane.autoAttempted) pane.queueAutoStart()
            if (pane.focusOrigin && pane.session.attached) Qt.callLater(pane.focusIfReady)
        }
        function onAccountWindowFinished() {
            pane.autoAttempted = false
            pane.accountReturned()
            Qt.callLater(() => { if (pane.pageActive && !pane.autoAttempted) pane.startNative() })
        }
    }
    Binding {
        target: pane.session
        property: "viewActive"
        value: pane.visible && pane.enabled && pane.focused
        when: !!pane.session && "viewActive" in pane.session
        restoreMode: Binding.RestoreBindingOrValue
    }
    Timer { id: autoStart; interval: 0; onTriggered: if (pane.pageActive && !pane.autoAttempted) pane.startNative() }

    component ModeButton: IslandButton {
        id: mode
        required property string page
        implicitHeight: 30
        leftPadding: 10
        rightPadding: 10
        checkable: false
        checked: pane.session.service === page
        highlighted: checked
        palette.highlight: Qt.colorEqual(pane.palette.highlightedText, "white")
            ? Qt.darker(pane.palette.highlight, 1.08) : pane.palette.highlight
        Accessible.checkable: true
        Accessible.checked: checked
        Accessible.name: pane.session.applicationName + " · " + text
        onClicked: if (!checked) pane.serviceModeRequested(page)
        Rectangle {
            anchors.fill: parent
            anchors.margins: 3
            visible: mode.highlighted && mode.visualFocus
            radius: 6
            color: "transparent"
            border.color: mode.palette.highlightedText
            Accessible.ignored: true
        }
    }

    contentItem: ColumnLayout {
        spacing: 4
        RowLayout {
            id: toolbar
            Layout.fillWidth: true
            spacing: 4
            AssistantModeBar {
                visible: !!pane.assistantController
                controller: pane.assistantController
                sectionId: pane.sectionId
                Layout.fillWidth: true
            }
            RowLayout {
                visible: pane.webAvailable && pane.session.supported
                spacing: 4
                ModeButton { objectName: "nativeModeApp"; page: pane.builtInApp; text: "App" }
                ModeButton { objectName: "nativeModeWeb"; page: pane.builtInApp + "-web"; text: "Web" }
            }
            IslandButton {
                visible: !!pane.builtInApp && pane.session.service === pane.builtInApp
                text: "Island"
                onClicked: pane.serviceModeRequested(pane.builtInApp + "-account")
            }
            QQC2.Label {
                visible: !pane.assistantController && !(pane.webAvailable && pane.session.supported)
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                text: pane.session.applicationName
                textFormat: Text.PlainText
                font.weight: Font.DemiBold
                elide: Text.ElideRight
                color: pane.palette.windowText
            }
            Item { visible: pane.webAvailable && pane.session.supported; Layout.fillWidth: true }
            IslandButton {
                objectName: "nativeAccountSignIn"
                implicitHeight: 30
                visible: pane.accountWindowSupported
                enabled: !pane.accountWindowBusy
                text: pane.accountWindowOpen ? "Finish sign-in" : "Sign in"
                onClicked: pane.accountWindowOpen ? pane.session.returnToIsland() : pane.session.openAccountWindow()
            }
            IslandButton {
                id: keyboardButton
                objectName: "nativeAppFocus"
                implicitHeight: 30
                implicitWidth: Math.ceil(focusText.advanceWidth) + leftPadding + rightPadding
                leftPadding: 8
                rightPadding: 8
                visible: pane.session.attached
                text: pane.focused ? "Focused" : "Focus"
                flat: !pane.focused
                TextMetrics { id: focusText; font: keyboardButton.font; text: "Focused" }
                Accessible.name: "Focus " + pane.session.applicationName
                Accessible.description: "Type in the app. Shift+F6 returns to Island controls."
                QQC2.ToolTip.text: Accessible.description
                QQC2.ToolTip.visible: hovered
                onClicked: if (host.item) host.item.focusClient()
            }
            IslandToolButton {
                id: optionsButton
                objectName: "nativeAppOptions"
                implicitHeight: 30
                text: "•••"
                Accessible.name: "Application options"
                onClicked: options.popup(optionsButton, optionsButton.width - options.width, optionsButton.height)
            }
        }
        Item {
            id: viewport
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.minimumHeight: 70
            clip: true
            Rectangle { anchors.fill: parent; color: pane.palette.base }
            Loader {
                id: host
                objectName: "native" + pane.session.applicationName + "HostLoader"
                anchors.fill: parent
                active: false
                visible: !pane.accountWindowOpen || pane.session.running
                onLoaded: item.start()
                onStatusChanged: if (status === Loader.Error) pane.session.hostFailed("The embedded view could not load. Open Island with the full Wayland build.")
                onActiveChanged: if (!active) pane.session.stop()
                Connections {
                    target: host.item
                    ignoreUnknownSignals: true
                    function onActivationRequested() { pane.activationRequested() }
                    function onHostError(message) { pane.session.hostFailed(message) }
                    function onControlsFocusRequested() { keyboardButton.forceActiveFocus(Qt.BacktabFocusReason) }
                }
            }
            ColumnLayout {
                id: emptyState
                objectName: "nativeAppState"
                visible: !pane.session.attached
                anchors.centerIn: parent
                width: Math.min(520, Math.max(0, parent.width - 20))
                spacing: 6
                QQC2.BusyIndicator {
                    visible: pane.waitingForClient && viewport.height > 100 && pane.resourceSettings.animationsEnabled !== false
                    running: visible && pane.visible
                    Layout.alignment: Qt.AlignHCenter
                    Layout.preferredWidth: 22
                    Layout.preferredHeight: 22
                    Accessible.ignored: true
                }
                QQC2.Label {
                    objectName: "nativeAppStatus"
                    Layout.fillWidth: true
                    text: pane.waitingForOpen ? qsTr("Open %1 to use your existing session.").arg(pane.session.applicationName)
                        : pane.accountWindowOpen ? "Finish signing in, then close the browser to return here."
                        : !pane.session.supported ? "Open Island with the full Wayland build to use embedded apps."
                        : pane.session.status
                    textFormat: Text.PlainText
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    color: pane.palette.windowText
                }
                RowLayout {
                    visible: !pane.waitingForClient && !pane.accountWindowOpen && !pane.accountWindowBusy && pane.autoAttempted && pane.session.supported
                    Layout.alignment: Qt.AlignHCenter
                    IslandButton {
                        objectName: "startNative" + pane.session.applicationName
                        implicitHeight: 30
                        text: pane.waitingForOpen ? qsTr("Open %1").arg(pane.session.applicationName) : qsTr("Retry")
                        highlighted: true
                        onClicked: pane.startNative()
                    }
                    IslandButton {
                        visible: pane.canSwitchDisplay
                        implicitHeight: 30
                        text: pane.canSwitchDisplay && pane.session.x11 ? "Try Wayland" : "Try X11"
                        onClicked: {
                            pane.session.useX11(!pane.session.x11)
                            pane.startNative()
                        }
                    }
                }
            }
        }
        QQC2.Label {
            objectName: "notionReturnLinkStatus"
            visible: pane.session.service === "notion" && !!pane.session.linkStatus
            text: pane.session.linkStatus || ""
            textFormat: Text.PlainText
            Layout.fillWidth: true
            color: pane.palette.placeholderText
            wrapMode: Text.Wrap
            maximumLineCount: 2
            elide: Text.ElideRight
        }
    }

    QQC2.Menu {
        id: options
        popupType: QQC2.Popup.Item
        palette: pane.palette
        QQC2.MenuItem { text: "Fit inside Island"; enabled: !!host.item; onTriggered: host.item.fit() }
        QQC2.MenuItem { objectName: "nativeInputStatusAction"; text: "Input status…"; enabled: !!host.item; onTriggered: pane.refreshInputStatus() }
        QQC2.MenuItem { objectName: "stopNative" + pane.session.applicationName; text: "Stop this Island session"; enabled: pane.session.running; onTriggered: pane.stopNative() }
        QQC2.MenuItem {
            text: "Use Web version"
            visible: pane.webAvailable && pane.session.service === pane.builtInApp
            enabled: visible
            height: visible ? implicitHeight : 0
            onTriggered: pane.serviceModeRequested(pane.builtInApp + "-web")
        }
    }
    QQC2.Popup {
        id: diagnostics
        popupType: QQC2.Popup.Item
        parent: pane
        anchors.centerIn: parent
        width: Math.max(0, Math.min(440, pane.width - 8))
        height: Math.max(0, Math.min(320, pane.height - 8))
        focus: true
        modal: true
        padding: 10
        palette: pane.palette
        closePolicy: QQC2.Popup.CloseOnEscape | QQC2.Popup.CloseOnPressOutside
        onOpened: if (diagnosticsBody.item) diagnosticsBody.item.textField.forceActiveFocus()
        onClosed: if (pane.visible && pane.enabled) optionsButton.forceActiveFocus(Qt.OtherFocusReason)
        background: Rectangle { radius: 10; color: pane.palette.window; border.color: pane.palette.mid }
        contentItem: Loader {
            id: diagnosticsBody
            active: diagnostics.visible
            sourceComponent: ColumnLayout {
                property alias textField: inputStatusText
                QQC2.Label { text: "Input status"; font.weight: Font.DemiBold; color: pane.palette.windowText }
                QQC2.ScrollView {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    contentWidth: availableWidth
                    clip: true
                    QQC2.TextArea {
                        id: inputStatusText
                        objectName: "nativeInputStatusText"
                        readOnly: true
                        selectByMouse: true
                        wrapMode: TextEdit.Wrap
                        text: JSON.stringify(pane.inputStatus, null, 2)
                        font.pixelSize: 11
                        Accessible.name: "Input status"
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    IslandButton { text: "Refresh"; onClicked: pane.refreshInputStatus() }
                    IslandButton { text: "Copy"; onClicked: { inputStatusText.selectAll(); inputStatusText.copy(); inputStatusText.deselect() } }
                    Item { Layout.fillWidth: true }
                    IslandButton { text: "Close"; Accessible.name: "Close input status"; onClicked: diagnostics.close() }
                }
            }
        }
    }
}
