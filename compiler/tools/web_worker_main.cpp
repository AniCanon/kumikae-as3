// Entry points used by web_worker_main.js inside its dedicated Web Worker.
#include "ir_binary.h"
#include "worker_session.h"
#include "web_atomic_cells.h"

#include <memory>

namespace {

struct Instance {
	std::unique_ptr<kas3::vm::WorkerSession> session;
	kas3::vm::WorkerReply reply;
};

} // namespace

extern "C" {

Instance *kas3_worker_open(const uint8_t *p_bytes, size_t p_length, uint32_t p_handler, uint32_t p_timeout) {
	auto instance = std::make_unique<Instance>();
	auto module = std::make_shared<kas3::ir::Module>();
	if (kas3::ir::read_binary(p_bytes, p_length, module.get()) || (p_handler != kas3::ir::NONE && p_handler >= module->classes.size())) {
		return nullptr;
	}
	instance->session = std::make_unique<kas3::vm::WorkerSession>(*module, p_handler, p_timeout, nullptr, kas3::vm::WorkerCode{},
			kas3::vm::WorkerImage{ module, {} });
	return instance.release();
}

bool kas3_worker_reload(Instance *p_worker, const uint8_t *p_bytes, size_t p_length, uint32_t p_handler) {
	auto module = std::make_shared<kas3::ir::Module>();
	if (kas3::ir::read_binary(p_bytes, p_length, module.get()) || p_handler >= module->classes.size()) return false;
	p_worker->session->reload({ std::move(module), {} }, p_handler);
	return true;
}

void kas3_worker_message(Instance *p_worker, uint32_t p_id, const uint8_t *p_data, size_t p_length) {
	kas3::vm::WorkerBytes message(p_data, p_data + p_length);
	if (kas3::vm::take_web_atomics(message)) p_worker->reply = p_worker->session->execute(p_id, message);
	else p_worker->reply = { p_id, {}, kas3::vm::WORKER_ATOMIC_ERROR };
	auto &reply = p_worker->reply;
	if (reply.error.empty() && !kas3::vm::send_web_atomics(reply.value)) reply.error = kas3::vm::WORKER_ATOMIC_ERROR;
	if (reply.error.empty()) reply.value.atomics.clear(); // The outgoing message now owns the buffers.
	else reply.value = {}; // A failed snapshot may already contain bytes and references to cells.
}

const uint8_t *kas3_worker_result(Instance *p_worker) { return p_worker->reply.value.data(); }
size_t kas3_worker_size(Instance *p_worker) { return p_worker->reply.value.size(); }
const char *kas3_worker_error(Instance *p_worker) { return p_worker->reply.error.c_str(); }
void kas3_worker_free(Instance *p_worker) { delete p_worker; }

}
