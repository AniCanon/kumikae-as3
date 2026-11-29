#pragma once
#include "no_engine.h"
#include <memory>

namespace kas3 {
std::unique_ptr<vm::NoEngine> make_godot_worker_engine();
}
