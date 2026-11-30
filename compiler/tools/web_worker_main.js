// Appended outside the Emscripten module factory. Open, requests and close use the same FIFO port.
(() => {
    let runtime;
    let instance;
    let chain = Promise.resolve();
    function withBytes(bytes, call) {
        const address = runtime._malloc(Math.max(bytes.length, 1));
        if (!address) throw new Error("Out of memory copying a worker message");
        try {
            runtime.HEAPU8.set(bytes, address);
            return call(address, bytes.length);
        } finally {
            runtime._free(address);
        }
    }
    async function dispatch(message) {
        if (message.program) {
            runtime = await createKumikaeWorker();
            instance = withBytes(message.program, (address, length) =>
                runtime._kas3_worker_open(address, length, message.handler, message.timeout));
            if (!instance) throw new Error("Cannot load the worker's AS3 program");
        } else if (message.reload) {
            const loaded = withBytes(message.reload, (address, length) =>
                runtime._kas3_worker_reload(instance, address, length, message.handler));
            if (!loaded) throw new Error("Cannot read the worker's edited AS3 program");
        } else if (message.close) {
            runtime._kas3_worker_free(instance);
            self.postMessage({closed: true});
            self.close();
        } else {
            runtime['kas3IncomingCells'] = message.cells;
            withBytes(message.bytes, (address, length) =>
                runtime._kas3_worker_message(instance, message.id, address, length));
            const error = runtime.UTF8ToString(runtime._kas3_worker_error(instance));
            const cells = runtime['kas3OutgoingCells'];
            runtime['kas3OutgoingCells'] = undefined;
            if (error) {
                self.postMessage({id: message.id, error});
            } else {
                const address = runtime._kas3_worker_result(instance);
                const bytes = runtime.HEAPU8.slice(address, address + runtime._kas3_worker_size(instance));
                self.postMessage({id: message.id, bytes, cells}, [bytes.buffer]);
            }
        }
    }
    self.onmessage = event => {
        chain = chain.then(() => dispatch(event.data));
        chain.catch(error => {
            self.postMessage({fatal: String(error)});
            self.close();
        });
    };
})();
