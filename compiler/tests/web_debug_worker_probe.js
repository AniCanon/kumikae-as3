async function probe(mode, handler, job) {
    const program = new Uint8Array(await (await fetch('program.kas3')).arrayBuffer());
    const file = 'res://Calculator.as';
    const pool = [], history = [];
    let fail;
    const fatal = new Promise((_, reject) => { fail = reject; });
    function expect(value, label) { if (!value) throw new Error(label); }
    function queue() {
        const items = [], pending = [];
        return {
            push: v => pending.length ? pending.shift()(v) : items.push(v),
            next: () => items.length ? Promise.resolve(items.shift()) : new Promise(r => pending.push(r))
        };
    }
    function open(name, klass, startup = false) {
        const worker = new Worker('kas3_worker_debug_' + mode + '.js');
        pool.push(worker);
        const channel = new MessageChannel(), events = queue(), replies = queue();
        channel.port1.onmessage = e => { history.push(name + "/" + e.data.kind + "/" + (e.data.frames?.[0]?.line || 0)); events.push(e.data); };
        worker.onmessage = e => { history.push(name + "/reply/" + e.data.id); if (e.data.fatal) fail(new Error(e.data.fatal)); replies.push(e.data); };
        worker.onerror = e => { events.push({error:e.message}); replies.push({error:e.message}); };
        worker.postMessage({program, handler:klass, timeout:10000, debug:{worker:name, port:channel.port2,
            waitForBreakpoints:startup}}, [channel.port2]);
        return {
            ready: async () => {
                const e = await events.next();
                expect(e.kind === 'ready' && e.backend === mode && e.worker === name, JSON.stringify(e));
            },
            bp: lines => channel.port1.postMessage({kind:'breakpoints', breakpoints:lines.map(line => ({source:file, line}))}),
            step: (stop, mode) => channel.port1.postMessage({kind:'step', stop, mode}),
            control: kind => channel.port1.postMessage({kind}),
            post: (id, values) => worker.postMessage({id, bytes:new Uint8Array(new Int32Array(values).buffer)}),
            stop: async (id, func, line) => {
                const e = await events.next(), frame = e.frames?.[0];
                expect(e.kind === 'stopped' && e.worker === name && e.request === id && frame.source === file &&
                    frame.function === 'Calculator/' + func && (!line || frame.line === line), JSON.stringify(e));
                return e;
            },
            reply: async (id, expected) => {
                const e = await replies.next();
                expect(e.id === id && e.bytes && new DataView(e.bytes.buffer).getInt32(0,true) === expected, JSON.stringify(e));
            }
        };
    }
    const timer = ms => new Promise(done => setTimeout(done, ms));
    let deadline;
    try {
        const run = async () => {
            const mail = open('mailbox', handler, true), jobs = open('pool-1', 0xffffffff, true);
            mail.post(41, [7]);
            await Promise.all([mail.ready(), jobs.ready()]);
            mail.bp([7]); jobs.bp([16]);
            let e = await mail.stop(41,'onMessage',7);
            expect(e.frames[0].locals.saved === 21 && e.frames[0].members.calls === 0, JSON.stringify(e));
            jobs.post(52,[job,1,5]);
            let j = await jobs.stop(52,'job',16);
            expect(j.frames[0].locals.value === 5 && j.frames[0].locals.saved === 20, JSON.stringify(j));
            jobs.step(j.stop,'over');
            j = await jobs.stop(52,'job',17);
            expect(j.frames[0].locals.saved === 25, JSON.stringify(j));
            jobs.control('disconnect'); await jobs.reply(52,25);
            // Resuming this job did not disturb the parked mailbox or its stable frame snapshot.
            mail.bp([]);
            mail.step(e.stop, 'into'); e = await mail.stop(41,'bump',11);
            expect(e.frames.length === 2 && e.frames[1].locals.saved === 21, JSON.stringify(e));
            mail.step(e.stop, 'over'); e = await mail.stop(41,'bump',12);
            expect(e.frames[0].members.calls === 1, JSON.stringify(e));
            mail.step(e.stop, 'out'); e = await mail.stop(41,'onMessage',8);
            expect(e.frames[0].locals.saved === 22, JSON.stringify(e));
            mail.post(42,[3]); mail.step(e.stop, 'continue');
            await mail.reply(41,22); await mail.reply(42,11);
            mail.bp([22]); mail.post(43,[-20000000]);
            e = await mail.stop(43,'busy',22);
            mail.bp([]); mail.step(e.stop,'continue');
            // Control on a different port must reach a running Wasm loop without SAB or busy waiting.
            await timer(15); mail.control('pause');
            e = await mail.stop(43,'busy');
            expect(e.reason === 'pause', JSON.stringify(e));
            mail.control('disconnect'); await mail.reply(43,10000000);
        };
        await Promise.race([run(), fatal, new Promise((_, reject) => { deadline = setTimeout(() => reject(new Error('worker debugger timed out: ' + history.join(' '))), 14000); })]);
        return 'WEB_DEBUG passed ' + mode + ' isolated=' + crossOriginIsolated;
    } finally {
        clearTimeout(deadline);
        pool.forEach(w => w.terminate());
    }
}
