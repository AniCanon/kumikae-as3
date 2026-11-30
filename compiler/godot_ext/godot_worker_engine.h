#pragma once
#include "no_engine.h"
#include <memory>

namespace kas3 {
void prepare_worker_singletons();
std::unique_ptr<vm::NoEngine> make_godot_worker_engine();
}
