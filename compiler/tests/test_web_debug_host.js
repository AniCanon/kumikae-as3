// Exercise the browser's real MessagePorts, including a stale UI resume and a late worker.
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const {MessageChannel} = require('node:worker_threads');
const {once} = require('node:events');

async function main() {
    const events = [];
    const timers = new Map();
    const waitForPacket = async port => (await once(port, 'message'))[0];
    const runtime = {};
    class DetailEvent { constructor(_type, options = {}) { this.detail = options.detail; } }
    const page = {MessageChannel, Map, CustomEvent:DetailEvent, performance,
        setTimeout(callback, delay) { timers.set(callback, delay); return callback; },
        clearTimeout(id) { timers.delete(id); },
        dispatchEvent: event => events.push(event.detail)};
    vm.createContext(page);
    const file = path.join(__dirname, '../godot_ext/web_debug_host.js');
    vm.runInContext(fs.readFileSync(file, 'utf8'), page);
    page.installKumikaeWorkerDebugger(runtime, true);
    const host = runtime.kas3WorkerDebugger;
    const api = page.kumikaeWorkerDebugger;
    const lane = host.open(9);
    assert.equal(lane.waitForBreakpoints, true);
    const points = [{source:'res://Game.as', line:7}];
    const configured = once(lane.port, 'message');
    api.send({kind:'breakpoints', breakpoints:points});
    assert.deepEqual((await configured)[0].breakpoints, points);
    lane.port.postMessage({kind:'ready', worker:'9', backend:'jspi'});
    lane.port.postMessage({kind:'stopped', worker:'9', stop:4, request:7, frames:[]});
    await new Promise(resolve => setTimeout(resolve, 15));
    assert.equal(events[events.length - 1].request, 7);
    assert.equal(api.send({kind:'step', worker:'9', stop:3, mode:'over'}), false);
    const step = once(lane.port, 'message');
    assert.equal(api.send({kind:'step', worker:'9', stop:4, mode:'into'}), true);
    assert.equal((await step)[0].mode, 'into');
    assert.equal(events[events.length - 1].kind, 'continued');
    const late = host.open(10);
    assert.equal(late.waitForBreakpoints, false);
    assert.deepEqual(JSON.parse(JSON.stringify(late.breakpoints)), points);
    const done = once(lane.port, 'message');
    api.send({kind:'disconnect'});
    assert.equal((await done)[0].kind, 'disconnect');
    const waiting = host.open(11);
    host.command({kind:'ping'});
    const lease = [...timers.entries()];
    assert.deepEqual(lease.map(entry => entry[1]), [15000]);
    waiting.port.postMessage({kind:'stopped', worker:'11', stop:5, request:2, frames:[]});
    const released = waitForPacket(waiting.port);
    lease[0][0]();
    assert.equal((await released).kind, 'disconnect');
    await new Promise(resolve => setImmediate(resolve));
    assert.equal(api.send({kind:'step', worker:'11', stop:5, mode:'over'}), false);
    const after = host.open(12);
    assert.equal(after.waitForBreakpoints, false);
    after.port.close();
    waiting.port.close();
    host.close(9);
    host.close(10);
    host.shutdown();
    lane.port.close();
    late.port.close();
    assert.equal(page.kumikaeWorkerDebugger, undefined);
    console.log('web debug host: OK');
}
main().catch(error => { console.error(error); process.exit(1); });
