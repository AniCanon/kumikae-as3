// Injected before Godot starts so the first worker sees breakpoints set before launch.
(() => {
    const api = () => globalThis.kumikaeWorkerDebugger;
    const events = [];
    let timer, busy = false, closed = false;
    const send = command => api()?.send(command);
    const online = () => {
        send(INITIAL_BREAKPOINTS);
        send({kind: "attach"});
    };
    async function poll() {
        if (busy || closed) return;
        clearTimeout(timer);
        busy = true;
        try {
            const reply = await fetch("/__kas3_worker_debug", {
                method: "POST", cache: "no-store",
                headers: {"Content-Type": "application/json", "X-Kumikae-Session": SESSION_TOKEN},
                body: JSON.stringify(events.splice(0))
            });
            if (!reply.ok) throw new Error("Session closed");
            for (const command of await reply.json()) {
                send(command);
                if (command.kind === "disconnect") closed = true;
            }
        } catch {
            closed = true;
            send({kind: "disconnect"});
        } finally {
            busy = false;
            if (!closed) timer = setTimeout(poll, events.length ? 0 : 120);
        }
    }
    globalThis.addEventListener("kumikae-worker-debug-online", online);
    globalThis.addEventListener("kumikae-worker-debug", event => { events.push(event.detail); poll(); });
    globalThis.addEventListener("pagehide", () => { closed = true; send({kind: "disconnect"}); });
    if (api()) online();
    poll();
})();
