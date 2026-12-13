// The C++ caller supplies islandPanelId, islandRemove and islandExpected.
// Only this panel and our own widget may be mutated. Existing applets stay put.
(function () {
    var pluginId = islandFullPanel ? islandFullPanelPluginId : "com.tigran.devisland";
    function isFullPanel(type) {
        return type === islandFullPanelPluginId || type === "com.tigran.devisland.fullpanel.v0350" || type === "com.tigran.devisland.fullpanel.v0340" || type === "com.tigran.devisland.fullpanel.v0331" || type === "com.tigran.devisland.fullpanel.v0330" || type === "com.tigran.devisland.fullpanel.v0322" || type === "com.tigran.devisland.fullpanel.v0321" || type === "com.tigran.devisland.fullpanel.v0320" || type === "com.tigran.devisland.fullpanel.v0311" || type === "com.tigran.devisland.fullpanel.v0310" || type === "com.tigran.devisland.fullpanel.v0301" || type === "com.tigran.devisland.fullpanel.v0300" || type === "com.tigran.devisland.fullpanel.v02910" || type === "com.tigran.devisland.fullpanel.v0299" || type === "com.tigran.devisland.fullpanel.v0298" || type === "com.tigran.devisland.fullpanel.v0297" || type === "com.tigran.devisland.fullpanel.v0296" || type === "com.tigran.devisland.fullpanel.v0295" || type === "com.tigran.devisland.fullpanel.v0294" || type === "com.tigran.devisland.fullpanel.v0293" || type === "com.tigran.devisland.fullpanel.v0292" || type === "com.tigran.devisland.fullpanel.v0291" || type === "com.tigran.devisland.fullpanel.v0290" || type === "com.tigran.devisland.fullpanel.v0285" || type === "com.tigran.devisland.fullpanel.v0284" || type === "com.tigran.devisland.fullpanel.v0283" || type === "com.tigran.devisland.fullpanel.v0282" || type === "com.tigran.devisland.fullpanel.v0281" || type === "com.tigran.devisland.fullpanel.v0280" || type === "com.tigran.devisland.fullpanel.v0271" || type === "com.tigran.devisland.fullpanel.v0270" || type === "com.tigran.devisland.fullpanel.v0260" || type === "com.tigran.devisland.fullpanel.v0250" || type === "com.tigran.devisland.fullpanel.v0240" || type === "com.tigran.devisland.fullpanel" || type === "com.tigran.devisland.fullpanel.v032" || type === "com.tigran.devisland.fullpanel.v033" || type === "com.tigran.devisland.fullpanel.v040" || type === "com.tigran.devisland.fullpanel.v050" || type === "com.tigran.devisland.fullpanel.v051" || type === "com.tigran.devisland.fullpanel.v060" || type === "com.tigran.devisland.fullpanel.v070" || type === "com.tigran.devisland.fullpanel.v080" || type === "com.tigran.devisland.fullpanel.v090" || type === "com.tigran.devisland.fullpanel.v0100" || type === "com.tigran.devisland.fullpanel.v0110" || type === "com.tigran.devisland.fullpanel.v0120" || type === "com.tigran.devisland.fullpanel.v0130" || type === "com.tigran.devisland.fullpanel.v0140" || type === "com.tigran.devisland.fullpanel.v0150" || type === "com.tigran.devisland.fullpanel.v0151" || type === "com.tigran.devisland.fullpanel.v0160" || type === "com.tigran.devisland.fullpanel.v0161" || type === "com.tigran.devisland.fullpanel.v0162" || type === "com.tigran.devisland.fullpanel.v0163" || type === "com.tigran.devisland.fullpanel.v0170" || type === "com.tigran.devisland.fullpanel.v0180" || type === "com.tigran.devisland.fullpanel.v0190" || type === "com.tigran.devisland.fullpanel.v0200" || type === "com.tigran.devisland.fullpanel.v0210" || type === "com.tigran.devisland.fullpanel.v0230" || type === "com.tigran.devisland.fullpanel.v0220";
    }
    function fail(message) { print(JSON.stringify({error: message})); }
    function collapsedHeight(value, fallback) {
        value = Number(value);
        return value >= 16 && value <= 256 && value === Math.round(value) ? value : fallback;
    }
    var panel = panelById(islandPanelId);
    if (!panel || panel.type !== "org.kde.panel" || panel.location !== "top") {
        fail("The selected native top panel no longer exists."); return;
    }
    if (panel.locked) { fail("Unlock widgets in Plasma Edit Mode, then retry."); return; }
    function signature(values) {
        return values.map(function (w) { return w.id + ":" + w.type; }).sort().join("|");
    }
    var current = [];
    var own = [];
    var ids = panel.widgetIds;
    for (var i = 0; i < ids.length; ++i) {
        var widget = panel.widgetById(ids[i]);
        if (widget) {
            current.push({id: widget.id, type: widget.type});
            if (widget.type === pluginId || (islandFullPanel && islandRemove && isFullPanel(widget.type))) own.push(widget);
        }
    }
    if (signature(current) !== signature(islandExpected)) {
        fail("The panel changed after the backup. Retry to take a fresh snapshot."); return;
    }
    if (own.length > 1) { fail("Multiple Dev Island widgets found; no changes made."); return; }
    if (islandRemove) {
        if (own.length === 1) {
            var restoreHeight = 0;
            var installedHeight = panel.height;
            if (islandFullPanel) {
                own[0].currentConfigGroup = ["General"];
                restoreHeight = Number(own[0].readConfig("originalPanelHeight", 44));
            }
            own[0].remove();
            if (islandFullPanel) panel.height = collapsedHeight(installedHeight, collapsedHeight(restoreHeight, 44));
        }
        print(JSON.stringify({action: "removed", panelId: panel.id})); return;
    }
    if (own.length === 1) {
        var repaired = false;
        if (islandFullPanel) {
            own[0].currentConfigGroup = ["General"];
            var savedHeight = Number(own[0].readConfig("originalPanelHeight", 44));
            var canonicalHeight = collapsedHeight(panel.height, collapsedHeight(savedHeight, 44));
            if (savedHeight !== canonicalHeight) own[0].writeConfig("originalPanelHeight", canonicalHeight);
            repaired = panel.height !== canonicalHeight;
            panel.height = canonicalHeight;
        }
        print(JSON.stringify({action: repaired ? "height-restored" : "already-present", panelId: panel.id, widgetId: own[0].id})); return;
    }
    var previousHeight = panel.height;
    var replaced = [];
    var previousWidgets = [];
    if (islandFullPanel) {
        // A separate package/module URL avoids replacing native libraries and
        // QML components that remain cached in the live plasmashell process.
        for (var j = 0; j < ids.length; ++j) {
            var previous = panel.widgetById(ids[j]);
            if (!previous) continue;
            if (isFullPanel(previous.type) && previous.type !== pluginId) {
                previous.currentConfigGroup = ["General"];
                previousHeight = collapsedHeight(previousHeight, Number(previous.readConfig("originalPanelHeight", 44)));
                replaced.push(previous.id);
                previousWidgets.push(previous);
            } else if (previous.type === "com.tigran.devisland") {
                replaced.push(previous.id);
                previousWidgets.push(previous);
            }
        }
    }
    var added = panel.addWidget(pluginId);
    if (!added || added.type !== pluginId) {
        fail("Plasma could not add Dev Island. The previous Island and native widgets were preserved."); return;
    }
    // Let the native layout choose the new control's insertion position.
    // Existing applets keep their order; no private reorder helper is needed.
    if (islandFullPanel) {
        previousHeight = collapsedHeight(previousHeight, 44);
        added.currentConfigGroup = ["General"];
        try {
            added.writeConfig("originalPanelHeight", previousHeight);
        } catch (error) {
            added.remove();
            fail("Cannot configure the new Island. The previous Island was preserved."); return;
        }
    }
    // Do not remove the working control until its replacement exists and is
    // configured. In particular, addWidget can fail in a running shell.
    for (var k = 0; k < previousWidgets.length; ++k) previousWidgets[k].remove();
    if (islandFullPanel) panel.height = previousHeight;
    print(JSON.stringify({action: "added", panelId: panel.id, widgetId: added.id, replacedWidgetIds: replaced}));
})();
