// Read-only Plasma Desktop scripting API. No writeConfig/addWidget/remove calls.
(function () {
    var result = { scriptingVersion: scriptingVersion, panels: [] };
    var existing = panels();
    for (var i = 0; i < existing.length; ++i) {
        var panel = existing[i];
        var snapshot = {
            id: panel.id, type: panel.type, location: panel.location, screen: panel.screen,
            height: panel.height, length: panel.length, lengthMode: panel.lengthMode,
            alignment: panel.alignment, hiding: panel.hiding, offset: panel.offset,
            floating: panel.floating, minimumLength: panel.minimumLength, maximumLength: panel.maximumLength,
            widgets: []
        };
        var ids = panel.widgetIds;
        for (var j = 0; j < ids.length; ++j) {
            var widget = panel.widgetById(ids[j]);
            if (widget) snapshot.widgets.push({ id: widget.id, type: widget.type });
        }
        result.panels.push(snapshot);
    }
    print(JSON.stringify(result, null, 2));
})();
