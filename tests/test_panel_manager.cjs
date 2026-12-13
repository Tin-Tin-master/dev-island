const fs = require('node:fs');
const vm = require('node:vm');
const assert = require('node:assert/strict');
const path = require('node:path');
const code = fs.readFileSync(path.join(__dirname, '../scripts/manage-panel-widget.js'), 'utf8');

function run({remove = false, own = 0, stale = false, locked = false, location = 'top', full = false, preview = false, previousFull = false, previousFullVersion = "0160", failAdd = false, failConfig = false, height = 44, storedHeight = 44, expectedHeight = 44} = {}) {
    let additions = 0, removals = 0, bottomReads = 0;
    const events = [];
    const originals = [
        {id: 54, type: 'org.kde.plasma.systemtray'},
        {id: 67, type: 'org.kde.plasma.digitalclock'},
        {id: 84, type: 'luisbocanegra.panel.colorizer'},
        {id: 96, type: 'com.github.testsnake.spaceraspager'},
    ].map(w => new Proxy(Object.freeze(w), {
        set() { throw Error('Existing widget was mutated'); }
    }));
    const widgets = [...originals];
    const pluginId = full ? 'com.tigran.devisland.fullpanel.v100' : 'com.tigran.devisland';
    if (preview) widgets.push({id: 98, type: 'com.tigran.devisland',
        remove() { events.push("remove:" + this.id); removals++; widgets.splice(widgets.indexOf(this), 1); }});
    if (previousFull) widgets.push({id: 99, type: 'com.tigran.devisland.fullpanel.v'+previousFullVersion,
        readConfig(key) { assert.equal(key, 'originalPanelHeight'); return storedHeight; },
        remove() { events.push("remove:" + this.id); removals++; widgets.splice(widgets.indexOf(this), 1); }});
    for (let i = 0; i < own; ++i) widgets.push({
        id: 101 + i, type: pluginId,
        readConfig(key, fallback) { return key === 'originalPanelHeight' ? storedHeight : fallback; },
        writeConfig(key, value) { assert.equal(key, 'originalPanelHeight'); assert.equal(value, expectedHeight); storedHeight = value; },
        remove() { events.push("remove:" + this.id); removals++; widgets.splice(widgets.indexOf(this), 1); }
    });
    const panel = new Proxy({
        id: 49, type: 'org.kde.panel', location, locked, height,
        get widgetIds() { return widgets.map(w => w.id); },
        widgetById(id) { return widgets.find(w => w.id === id); },
        addWidget(type) {
            assert.equal(type, pluginId); additions++; events.push("add");
            if (failAdd) return null;
            const result = {id: 111, type, index: -1,
                remove() { events.push('remove:new'); widgets.splice(widgets.indexOf(this), 1); },
                writeConfig(key, value) { events.push('configure'); if (failConfig) throw Error('write failed'); assert.equal(key, 'originalPanelHeight'); assert.equal(value, expectedHeight); }};
            widgets.push(result); return result;
        }
    }, {set(target, key, value) {
        if (full && key === 'height' && value === expectedHeight) { target[key] = value; return true; }
        throw Error('Unexpected panel settings mutation');
    }});
    const expected = widgets.map(w => ({id: w.id, type: w.type}));
    if (stale) expected.pop();
    let output;
    vm.runInNewContext(code, {
        islandPanelId: 49, islandRemove: remove, islandExpected: expected, islandFullPanel: full,
        islandFullPanelPluginId: 'com.tigran.devisland.fullpanel.v100',
        panelById(id) { if (id !== 49) { bottomReads++; throw Error('Wrong panel accessed'); } return panel; },
        print(text) { output = JSON.parse(text); }
    });
    assert.equal(bottomReads, 0);
    originals.forEach(w => assert.ok(widgets.includes(w), 'Original widget lost'));
    return {output, additions, removals, widgets, events, height:panel.height, storedHeight};
}
let result = run();
assert.equal(result.output.action, 'added'); assert.equal(result.additions, 1);
result = run({own: 1});
assert.equal(result.output.action, 'already-present'); assert.equal(result.additions, 0);
result = run({own: 1, remove: true});
assert.equal(result.output.action, 'removed'); assert.equal(result.removals, 1);
for (const options of [{stale: true}, {locked: true}, {location: 'bottom'}, {own: 2}]) {
    result = run(options);
    assert.ok(result.output.error); assert.equal(result.additions + result.removals, 0);
}
result = run({full: true, preview: true});
assert.equal(result.output.action, 'added');
assert.equal(result.removals, 1);
assert.ok(!result.widgets.some(w => w.type === 'com.tigran.devisland'));
assert.ok(result.widgets.some(w => w.type === 'com.tigran.devisland.fullpanel.v100'));
result = run({full: true, remove: true, own: 1});
assert.equal(result.removals, 1);
result = run({full: true, previousFull: true});
assert.equal(result.removals, 1); assert.equal(result.additions, 1);
assert.deepEqual(result.output.replacedWidgetIds, [99]);
assert.ok(!result.widgets.some(w => w.type === 'com.tigran.devisland.fullpanel.v090'));
result = run({full: true, remove: true, previousFull: true});
assert.equal(result.removals, 1); assert.equal(result.additions, 0);
console.log('Panel mutations preserve original applets and refuse stale or ambiguous targets.');

for (const options of [{failAdd:true}, {failConfig:true}]) {
    result = run({full:true, previousFull:true, ...options});
    assert.ok(result.output.error);
    assert.ok(result.widgets.some(w => w.id === 99), 'Previous Island must survive failed replacement');
    assert.equal(result.removals, 0);
}
result = run({full:true, previousFull:true});
assert.deepEqual(result.events, ['add', 'configure', 'remove:99']);

for (const options of [{own:1}, {previousFull:true}, {previousFull:true, storedHeight:632}]) {
    result=run({full:true,height:632,...options});
    assert.equal(result.height,44,'Enable must repair an expanded saved height');
}

result=run({full:true,previousFull:true,previousFullVersion:"0240"});
assert.deepEqual(result.events,["add","configure","remove:99"]);
assert.ok(result.widgets.some(w=>w.type==="com.tigran.devisland.fullpanel.v100"));

result=run({full:true,previousFull:true,previousFullVersion:"0283"});
assert.deepEqual(result.events,["add","configure","remove:99"]);
assert.deepEqual(result.output.replacedWidgetIds,[99]);

result=run({full:true,previousFull:true,previousFullVersion:"0284"});
assert.deepEqual(result.events,["add","configure","remove:99"]);
assert.deepEqual(result.output.replacedWidgetIds,[99]);

for (const previousFullVersion of ["0285", "0290", "0291", "0292", "0293", "0294", "0295", "0296", "0297", "0298", "0299", "02910", "0300", "0301", "0310", "0311", "0320", "0321", "0322", "0330", "0331", "0340", "0350"]) {
    result=run({full:true,previousFull:true,previousFullVersion});
    assert.deepEqual(result.events,["add","configure","remove:99"]);
    assert.deepEqual(result.output.replacedWidgetIds,[99]);
    assert.ok(result.widgets.some(w=>w.type==="com.tigran.devisland.fullpanel.v100"));
    assert.ok(!result.widgets.some(w=>w.type==="com.tigran.devisland.fullpanel.v"+previousFullVersion));
    result=run({full:true,remove:true,previousFull:true,previousFullVersion});
    assert.equal(result.removals,1);assert.equal(result.additions,0);
}

// A user can change the bar height after installing the previous Island.
for (const options of [{own:1}, {previousFull:true}, {own:1,remove:true}]) {
    result = run({full:true, height:60, storedHeight:44, expectedHeight:60, ...options});
    assert.equal(result.height, 60);
    if (options.own && !options.remove) assert.equal(result.storedHeight, 60);
}
