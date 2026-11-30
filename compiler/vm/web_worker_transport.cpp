#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
#include "web_worker_source.h"
#include "web_atomic_cells.h"
#include "worker_transport.h"
#include "ir_binary.h"

#include <emscripten.h>

namespace kas3::vm {
namespace {

WebWorkerSource read_source = nullptr;

// The port table belongs to this Wasm instance. Only copied buffers leave its heap.
EM_JS(int, browser_cores, (), {
	return typeof Worker === 'function' ? (globalThis.navigator?.hardwareConcurrency || 2) : -1;
});

// EM_JS stringifies its argument. Expand these two operations first so shipping workers carry
// exactly the ordinary FIFO transport even when the kit also contains the debugger.
#define KAS3_PORT_JS(...) EM_JS(__VA_ARGS__)
#if defined(KAS3_WEB_SOURCE_DEBUGGER)
#define KAS3_DEBUG_CLOSED(id) Module.kas3WorkerDebugger?.close(id);
#define KAS3_SEND_OPEN const debug = Module.kas3WorkerDebugger?.open(id); \
	worker.postMessage({program: bytes, handler, timeout, debug}, debug ? [bytes.buffer, debug.port] : [bytes.buffer]);
#else
#define KAS3_DEBUG_CLOSED(id)
#define KAS3_SEND_OPEN worker.postMessage({program: bytes, handler, timeout}, [bytes.buffer]);
#endif

KAS3_PORT_JS(int, open_port, (const uint8_t *source, size_t length, const uint8_t *program, size_t size, uint32_t handler, uint32_t timeout), {
	const state = Module['kas3WorkerPorts'] || (Module['kas3WorkerPorts'] = {next: 0, ports: new Map()});
	let url;
	let worker;
	try {
		url = URL.createObjectURL(new Blob([HEAPU8.slice(source, source + length)], {type: 'text/javascript'}));
		worker = new Worker(url);
	} catch (error) {
		if (url) URL.revokeObjectURL(url);
		return 0;
	}
	const id = ++state.next;
	const port = {worker, url, closing: false, ended: false, pending: new Set(), replies: [], head: 0};
	state.ports.set(id, port);
	const text = new TextEncoder();
	port.fail = message => {
		if (port.ended) return;
		port.ended = true;
		const error = text.encode(message);
		for (const request of port.pending) port.replies.push({id: request, error});
		port.pending.clear();
		KAS3_DEBUG_CLOSED(id)
		worker.terminate();
	};
	worker.onerror = event => { event.preventDefault(); port.fail(event.message || 'Web worker failed'); };
	worker.onmessageerror = () => port.fail('Web worker reply could not be read');
	worker.onmessage = event => {
		const reply = event.data;
		if (reply.fatal) { port.fail(reply.fatal); return; }
		if (reply.closed) {
			if (port.pending.size) port.fail('Web worker closed before replying');
			else port.ended = true;
			KAS3_DEBUG_CLOSED(id)
			return;
		}
		if (port.pending.delete(reply.id)) {
			port.replies.push(reply.error ? {id: reply.id, error: text.encode(reply.error)} : reply);
		}
	};
	try {
		const bytes = HEAPU8.slice(program, program + size);
		KAS3_SEND_OPEN
	} catch (error) {
		KAS3_DEBUG_CLOSED(id)
		worker.terminate();
		URL.revokeObjectURL(url);
		state.ports.delete(id);
		return 0;
	}
	return id;
});

EM_JS(void, reload_port, (int id, const uint8_t *program, size_t size, uint32_t handler), {
	const port = Module['kas3WorkerPorts'].ports.get(id);
	if (port.closing || port.ended) return;
	try {
		const bytes = HEAPU8.slice(program, program + size);
		port.worker.postMessage({reload: bytes, handler}, [bytes.buffer]);
	} catch (error) {
		port.fail(String(error));
	}
});

EM_JS(int, send_port, (int port_id, uint32_t id, const uint8_t *input, size_t size), {
	const port = Module['kas3WorkerPorts'].ports.get(port_id);
	const cells = Module['kas3OutgoingCells'];
	Module['kas3OutgoingCells'] = undefined;
	if (port.closing || port.ended) return 0;
	try {
		const bytes = HEAPU8.slice(input, input + size);
		port.worker.postMessage({id, bytes, cells}, [bytes.buffer]);
		port.pending.add(id);
		return 1;
	} catch (error) {
		port.fail(String(error));
		return 0;
	}
});

EM_JS(int, peek_port, (int port_id, uint32_t *info), {
	const port = Module['kas3WorkerPorts'].ports.get(port_id);
	const reply = port.replies[port.head];
	if (!reply) return 0;
	HEAPU32[info >>> 2] = reply.id;
	HEAPU32[(info >>> 2) + 1] = reply.bytes ? reply.bytes.byteLength : 0;
	HEAPU32[(info >>> 2) + 2] = reply.error ? reply.error.byteLength : 0;
	return 1;
});

EM_JS(void, take_port, (int port_id, uint8_t *data, char *error), {
	const port = Module['kas3WorkerPorts'].ports.get(port_id);
	const reply = port.replies[port.head];
	Module['kas3IncomingCells'] = reply.cells;
	if (reply.bytes) HEAPU8.set(reply.bytes, data);
	if (reply.error) HEAPU8.set(reply.error, error);
	port.replies[port.head++] = null;
	if (port.head === port.replies.length) { port.replies.length = 0; port.head = 0; }
});

EM_JS(void, close_port, (int port_id), {
	const port = Module['kas3WorkerPorts'].ports.get(port_id);
	if (!port.closing && !port.ended) {
		port.closing = true;
		try { port.worker.postMessage({close: true}); } catch (error) { port.fail(String(error)); }
	}
});

EM_JS(int, port_finished, (int port_id), {
	const port = Module['kas3WorkerPorts'].ports.get(port_id);
	return port.ended && port.head === port.replies.length;
});

KAS3_PORT_JS(void, release_port, (int port_id), {
	const ports = Module['kas3WorkerPorts'].ports;
	const port = ports.get(port_id);
	KAS3_DEBUG_CLOSED(port_id)
	port.worker.terminate();
	URL.revokeObjectURL(port.url);
	ports.delete(port_id);
});

class BrowserWorker final : public WorkerTransport {
	int port_;
public:
	explicit BrowserWorker(int p_port) : port_(p_port) {}
	~BrowserWorker() override { interrupt(); }
	void interrupt() override {
		if (port_) release_port(port_);
		port_ = 0;
	}
	bool shares_atomic_cells() const override { return web_shared_atomics(); }
	bool post(uint32_t p_id, WorkerBytes p_input) override {
		return port_ && send_web_atomics(p_input) && send_port(port_, p_id, p_input.data(), p_input.size());
	}
	void reload(WorkerImage p_image, uint32_t p_handler) override {
		if (!port_) return;
		if (!p_image.packed) p_image.packed = std::make_shared<const std::vector<uint8_t>>(ir::write_binary(*p_image.module));
		reload_port(port_, p_image.packed->data(), p_image.packed->size(), p_handler);
	}
	bool poll(WorkerReply &r_reply) override {
		uint32_t info[3];
		if (!port_ || !peek_port(port_, info)) {
			return false;
		}
		r_reply.id = info[0];
		r_reply.value.resize(info[1]);
		r_reply.error.resize(info[2]);
		take_port(port_, r_reply.value.data(), r_reply.error.data());
		if (!take_web_atomics(r_reply.value)) r_reply.error = WORKER_ATOMIC_ERROR;
		return true;
	}
	void close() override { if (port_) close_port(port_); }
	bool finished() override { return !port_ || port_finished(port_); }
};

} // namespace

void set_web_worker_source(WebWorkerSource p_source) {
	read_source = p_source;
}

unsigned worker_capacity() {
	const int cores = read_source ? browser_cores() : -1;
	return cores < 0 ? 0u : job_capacity(static_cast<unsigned>(cores));
}

std::unique_ptr<WorkerTransport> open_worker_transport(const ir::Module &p_module, uint32_t p_handler, uint32_t p_timeout_ms, WorkerCode, WorkerImage) {
	if (!read_source) {
		return nullptr;
	}
	const WorkerBytes source = read_source();
	if (source.empty()) {
		return nullptr;
	}
	const WorkerBytes program = ir::write_binary(p_module);
	const int port = open_port(source.data(), source.size(), program.data(), program.size(), p_handler, p_timeout_ms);
	return port ? std::make_unique<BrowserWorker>(port) : nullptr;
}

} // namespace kas3::vm
#endif
