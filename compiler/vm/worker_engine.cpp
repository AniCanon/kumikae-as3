#include "worker_engine.h"

namespace kas3::vm {
namespace {
WorkerEngineFactory factory = nullptr; // Set during extension initialization, cleared after all workers are joined.
}

void set_worker_engine_factory(WorkerEngineFactory p_factory) { factory = p_factory; }

std::unique_ptr<NoEngine> make_worker_engine() { return factory ? factory() : nullptr; }

bool supports_worker_type(std::string_view p_name) {
	if (p_name == "AtomicInt") {
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
		return false;
#else
		return true;
#endif
	}
	if (p_name == "Vector2" || p_name == "Color" || p_name == "Image") return factory != nullptr;
	for (auto name : { "Boolean", "byte", "int", "uint", "Int64", "float", "Number", "String", "Array", "Object" }) {
		if (p_name == name) return true;
	}
	return false;
}

} // namespace kas3::vm
