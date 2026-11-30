// Appended only to a debug kernel. An async Wasm entry owns its input buffer until its stack resumes.
(() => {
    let runtime;
    let instance = 0;
    let control;
    let chain = Promise.resolve();
    async function call(name, args) {
        return runtime.ccall('kas3_worker_' + name, 'number', args.map(() => 'number'), args, {async:true});
    }
    async function withBytes(bytes, run) {
        const address = runtime._malloc(Math.max(1, bytes.length));
        if (!address) throw new Error('Out of memory copying a worker message');
        try {
            runtime.HEAPU8.set(bytes, address);
            return await run(address, bytes.length);
        } finally {
            runtime._free(address);
        }
    }
    async function dispatch(message) {
        if (message.program) {
            runtime = await createKumikaeWorker();
            if (message.debug?.port) {
                control = createWorkerDebugControl(message.debug, runtime._kas3_debug_jspi() ? 'jspi' : 'asyncify');
                runtime['kas3Debugger'] = control;
                await control.initialized;
            }
            instance = await withBytes(message.program, (p, n) => call('open', [p, n, message.handler, message.timeout]));
            if (!instance) throw new Error('Cannot load the worker\'s AS3 program');
        } else if (message.reload) {
            if (control) control.request = 0;
            const ok = await withBytes(message.reload, (p, n) => call('reload', [instance, p, n, message.handler]));
            if (!ok) throw new Error('Cannot read the worker\'s edited AS3 program');
        } else if (message.close) {
            if (control) control.disconnect();
            await call('free', [instance]);
            self.postMessage({closed:true});
            self.close();
        } else {
            if (control) control.request = message.id;
            runtime['kas3IncomingCells'] = message.cells;
            await withBytes(message.bytes, (p, n) => call('message', [instance, message.id, p, n]));
            const error = runtime.UTF8ToString(runtime._kas3_worker_error(instance));
            const cells = runtime['kas3OutgoingCells'];
            runtime['kas3OutgoingCells'] = undefined;
            if (error) self.postMessage({id:message.id, error});
            else {
                const start = runtime._kas3_worker_result(instance);
                const bytes = runtime.HEAPU8.slice(start, start + runtime._kas3_worker_size(instance));
                self.postMessage({id:message.id, bytes, cells}, [bytes.buffer]);
            }
        }
    }
    self.onmessage = ({data}) => {
        chain = chain.then(() => dispatch(data));
        chain.catch(error => {
            if (control) control.disconnect();
            self.postMessage({fatal:String(error)});
            self.close();
        });
    };
})();
