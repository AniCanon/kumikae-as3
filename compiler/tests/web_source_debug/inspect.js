// An editor issues the same commands through the page API as a remote Godot debugger session.
(function () {
    const source = 'res://DebugMail.as';
    let api, step = 0, firstWorker, backgroundFrames = 0, stop, result = false;
    const backends = new Set();
    const output = console.log.bind(console);
    const fail = message => output('WEB_DEBUG_RESULT ' + JSON.stringify({error:String(message)}));
    function issue(mode, packet) {
        if (!api.send({kind:'step', worker:packet.worker, stop:packet.stop, mode})) throw Error('stale '+mode);
    }
    function stopped(packet) {
        const top = packet.frames[0];
        const expected = [['onMessage', L_CALL,'saved',21], ['bump', L_INC,'value',21], ['bump', L_RET,'value',21],
            ['onMessage', L_OUT,'saved',22], ['add', L_JOB,'subtotal',38]][step];
        if (!expected || top.source !== source || !top.function.includes(expected[0]) || top.line !== expected[1] ||
                Number(top.locals[expected[2]]) !== expected[3]) throw Error(JSON.stringify({step,expected,packet}));
        if (step === 0) {
            if (packet.request !== 1) throw Error('wrong mailbox request');
            firstWorker = packet.worker;
            stop = packet;
        } else if (step < 4 && packet.worker !== firstWorker) throw Error('stepped another worker');
        else if (step === 1) issue('over',packet);
        else if (step === 2) issue('out',packet);
        else if (step === 3) {
            api.send({kind:'breakpoints',breakpoints:[{source,line:L_JOB}]});
            issue('continue',packet);
        } else {
            if (packet.worker === firstWorker) throw Error('job reused the active mailbox identity');
            api.send({kind:'disconnect'});
        }
        step++;
    }
    window.addEventListener('kumikae-worker-debug-online', () => {
        api = window.kumikaeWorkerDebugger;
        api.send({kind:'breakpoints', breakpoints:[{source,line:L_CALL},{source,line:L_JOB}]});
    });
    window.addEventListener('kumikae-worker-debug', ({detail}) => {
        try {
            if (detail.kind === 'ready') backends.add(detail.backend);
            if (detail.kind === 'stopped') stopped(detail);
        } catch(error) { fail(error); }
    });
    console.log = (...args) => {
        output(...args);
        const line = args.join(' ');
        if (line.includes('KAS3_OTHER_FRAME') && stop && ++backgroundFrames === 3) {
            const packet = stop; stop = null;
            try { issue('into',packet); } catch(error) { fail(error); }
        }
        if (line.includes('KAS3_GAME_DONE') && !result) {
            result = true;
            output('WEB_DEBUG_RESULT '+JSON.stringify({step,backgroundFrames,backends:[...backends],line,isolated:crossOriginIsolated}));
        }
    };
})();

