'use strict';
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const source = fs.readFileSync(path.join(__dirname, '../scripts/inspect-panels.js'), 'utf8');

// Frozen objects and throwing setters catch accidental panel/widget mutations.
let mutations = 0;
const readonly = object => new Proxy(Object.freeze(object), {
  set() { mutations++; throw new Error('Panel inspector attempted a write'); },
  deleteProperty() { mutations++; throw new Error('Panel inspector attempted a delete'); }
});
const widgets = [readonly({id: 20, type: 'org.kde.plasma.digitalclock'}),
                 readonly({id: 21, type: 'org.kde.plasma.systemtray'})];
const panel = readonly({id: 3, type: 'org.kde.panel', location: 'top', screen: 0,
  height: 44, length: 992, lengthMode: 'fit', alignment: 'center', hiding: 'autohide',
  floating: true, offset: 26, minimumLength: 420, maximumLength: 1550,
  widgetIds: Object.freeze([20, 21, 99]), widgetById(id) { return widgets.find(w => w.id === id); },
  writeConfig() { throw new Error('writeConfig must never be called'); },
  addWidget() { throw new Error('addWidget must never be called'); },
  remove() { throw new Error('remove must never be called'); }});
let output;
vm.runInNewContext(source, {panels: () => [panel], scriptingVersion: 66, print: s => {output = s;}}, {timeout: 1000});
const report = JSON.parse(output);
assert.equal(report.panels[0].id, 3);
for (const key of ['height','length','lengthMode','alignment','hiding','offset','floating','minimumLength','maximumLength']) {
  assert.equal(report.panels[0][key], panel[key]);
}
assert.deepEqual(report.panels[0].widgets, [{id: 20, type: widgets[0].type}, {id: 21, type: widgets[1].type}]);
assert.equal(mutations, 0);
vm.runInNewContext(source, {panels: () => [], scriptingVersion: 66, print: s => {output = s;}}, {timeout: 1000});
assert.deepEqual(JSON.parse(output).panels, []);
console.log('Read-only inspector: widget enumeration, missing widget, empty panel list passed.');
