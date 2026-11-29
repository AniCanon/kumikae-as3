// An embedding can install a restricted engine per isolated VM. Standalone and browser workers have none.
#pragma once

#include "no_engine.h"

#include <memory>

namespace kas3::vm {

using WorkerEngineFactory = std::unique_ptr<NoEngine> (*)();
void set_worker_engine_factory(WorkerEngineFactory p_factory);
std::unique_ptr<NoEngine> make_worker_engine();
bool supports_worker_type(std::string_view p_name);

} // namespace kas3::vm
