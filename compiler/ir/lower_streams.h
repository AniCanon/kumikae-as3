// The pull protocol implemented by script streams, task-result streams and Godot signal streams.
#pragma once

#include "lowerer.h"

namespace kas3 {
namespace ir {

class Streams {
	Lowerer &l_;

public:
	explicit Streams(Lowerer &p_lowerer) : l_(p_lowerer) {}
	static constexpr uint32_t CURRENT = 0;
	static constexpr uint32_t ACTIVE = 1;
	static constexpr uint32_t ADVANCE = 0;
	static constexpr uint32_t CLOSE = 1;
	uint32_t base(const Type *p_stream);
	uint32_t buffered(const Type *p_stream);
	void finish(FunctionDecl *p_decl);
};

} // namespace ir
} // namespace kas3
