// Runs only when a Web source-debug export has a worker kit. Each port belongs to one running worker.
function installKumikaeWorkerDebugger(runtime, remote) {
    const lanes = new Map();
    const outgoing = [];
    let breakpoints = [];
    let waiting = remote;
    let timer;

    function publish(event) {
        if (remote) outgoing.push(event);
        globalThis.dispatchEvent(new CustomEvent('kumikae-worker-debug', {detail:event}));
    }
    function disconnect() {
        waiting = false;
        breakpoints = [];
        clearTimeout(timer);
        for (const lane of lanes.values()) {
            lane.port.postMessage({kind:'disconnect'});
            if (lane.stop) publish({kind:'continued', worker:lane.id, stop:lane.stop.stop});
            close(lane.id);
        }
    }
    // Godot 4.7 leaves EngineDebugger active if a remote peer disappears at a breakpoint.
    function heartbeat() {
        clearTimeout(timer);
        timer = setTimeout(() => { remote = false; outgoing.length = 0; disconnect(); }, 15000);
    }
    function send(command) {
        if (!command || typeof command !== 'object') return false;
        switch (command.kind) {
        case 'attach':
            for (const lane of lanes.values()) {
                if (lane.ready) publish(lane.ready);
                if (lane.stop) publish(lane.stop);
            }
            return true;
        case 'ping':
            return true;
        case 'breakpoints':
            if (!Array.isArray(command.breakpoints)) return false;
            breakpoints = command.breakpoints.filter(point => point && typeof point.source === 'string' &&
                Number.isSafeInteger(point.line) && point.line > 0);
            waiting = false;
            for (const lane of lanes.values()) lane.port.postMessage({kind:'breakpoints', breakpoints});
            return true;
        case 'disconnect':
            disconnect();
            return true;
        }
        const lane = lanes.get(command.worker);
        if (!lane) return false;
        if (command.kind === 'pause') {
            lane.port.postMessage({kind:'pause'});
            return true;
        }
        if (command.kind !== 'step' || !lane.stop || lane.stop.stop !== command.stop ||
                !['continue','into','over','out'].includes(command.mode)) return false;
        lane.stop = null;
        lane.port.postMessage(command);
        publish({kind:'continued', worker:lane.id, stop:command.stop});
        return true;
    }
    function open(id) {
        const worker = String(id);
        const channel = new MessageChannel();
        const lane = {id:worker, port:channel.port1, ready:null, stop:null};
        lanes.set(worker, lane);
        lane.port.onmessage = ({data}) => {
            if (lanes.get(worker) !== lane || !data || data.worker !== worker) return;
            if (data.kind === 'ready') lane.ready = data;
            else if (data.kind === 'stopped') lane.stop = data;
            else return;
            publish(data);
        };
        return {port:channel.port2, worker, breakpoints, waitForBreakpoints:waiting};
    }
    function close(id) {
        const worker = String(id);
        const lane = lanes.get(worker);
        if (!lane) return;
        lane.port.close();
        lanes.delete(worker);
        publish({kind:'exited', worker});
    }
    runtime.kas3WorkerDebugger = {open, close, outgoing, command(message) {
        if (message.kind === 'disconnect') {
            remote = false;
            outgoing.length = 0;
        } else {
            remote = true;
            heartbeat();
        }
        return send(message);
    }, shutdown() {
        disconnect();
        outgoing.length = 0;
        delete globalThis.kumikaeWorkerDebugger;
        delete runtime.kas3WorkerDebugger;
    }};
    globalThis.kumikaeWorkerDebugger = {send};
    if (remote) { heartbeat(); publish({kind:'hello'}); }
    globalThis.dispatchEvent(new CustomEvent('kumikae-worker-debug-online'));
}

