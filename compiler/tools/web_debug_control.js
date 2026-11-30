// A dedicated control port remains responsive while an AS3 request is suspended in Wasm.
function createWorkerDebugControl(config, backend) {
    const port = config.port;
    let sources = new Map();
    let resume;
    let start;
    let serial = 0;
    const modes = new Map([['continue', 0], ['into', 1], ['over', 2], ['out', 3]]);
    function replace(points) {
        sources = new Map();
        for (const point of points || []) {
            if (typeof point?.source !== 'string' || !Number.isSafeInteger(point.line) || point.line < 1) continue;
            if (!sources.has(point.source)) sources.set(point.source, new Set());
            sources.get(point.source).add(point.line);
        }
    }
    replace(config.breakpoints);
    const control = {
        connected: true, pause: false, revision: 1, request: 0, frames: [],
        initialized: config.waitForBreakpoints ? new Promise(done => { start = done; }) : Promise.resolve(),
        watches(source) { return sources.has(source); },
        matches(source, line) { return sources.get(source)?.has(line) || false; },
        park(reason, frames) {
            if (!this.connected) return Promise.resolve(0);
            return new Promise(done => {
                resume = done;
                port.postMessage({kind:'stopped', worker:config.worker, stop:++serial, request:this.request, reason, frames});
            });
        },
        disconnect() {
            if (!this.connected) return;
            this.connected = false;
            if (start) start();
            if (resume) resume(0);
            start = resume = null;
            port.close();
        }
    };
    port.onmessage = ({data}) => {
        if (data?.kind === 'disconnect') control.disconnect();
        else if (data?.kind === 'breakpoints') {
            replace(data.breakpoints);
            control.revision++;
            if (start) { start(); start = null; }
        } else if (data?.kind === 'pause' && !resume) control.pause = true;
        else if (data?.kind === 'step' && resume && data.stop === serial && modes.has(data.mode)) {
            const done = resume;
            resume = null;
            done(modes.get(data.mode));
        }
    };
    port.onmessageerror = () => control.disconnect();
    port.addEventListener('close', () => control.disconnect());
    port.postMessage({kind:'ready', worker:config.worker, backend});
    return control;
}
