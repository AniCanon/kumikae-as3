#include "lower_sequence_live.h"

#include <algorithm>
#include <deque>
#include <set>

namespace kas3 {
namespace ir {

namespace {

using Regs = std::set<uint32_t>;
using Yields = std::vector<std::pair<uint32_t, uint32_t>>;

struct Block {
	std::vector<uint32_t> next;
	std::vector<std::pair<uint32_t, uint32_t>> handlers; // Target and register assigned by the catch.
	std::vector<uint32_t> predecessors;
	Regs used;
	Regs defined;
	Regs live;
};

bool terminates(Op p_op) {
	return p_op == Op::Return || p_op == Op::ReturnVoid || p_op == Op::Throw || p_op == Op::Rethrow || p_op == Op::Jump;
}

void uses(Block &p_block, const Function &p_fn, const Instruction &p_in) {
	if (p_in.op == Op::ArgMissing || p_in.op == Op::Arguments) {
		return; // Their results were captured by the factory at the real call.
	}
	const char *shape = op_shape(p_in.op);
	const bool writes = (shape[0] == 'R' || shape[0] == 'r') && !first_is_read(p_in.op) && p_in.a != NONE;
	const auto read = [&](uint32_t r) {
		if (r != NONE && !p_block.defined.count(r)) {
			p_block.used.insert(r);
		}
	};
	const uint32_t args[] = { p_in.a, p_in.b, p_in.c };
	for (uint32_t i = 0; i < 3; ++i) {
		if (shape[i] == 'A') {
			for (uint32_t r : p_fn.argument_lists[args[i]]) {
				read(r);
			}
		} else if ((shape[i] == 'R' || shape[i] == 'r') && (i || !writes)) {
			read(args[i]);
		}
	}
	if (writes) {
		p_block.defined.insert(p_in.a);
	}
}

std::vector<uint32_t> boundaries(const Function &p_fn, const Yields &p_yields, const std::vector<uint32_t> &p_entries) {
	std::set<uint32_t> starts = { 0, static_cast<uint32_t>(p_fn.code.size()) };
	starts.insert(p_entries.begin(), p_entries.end());
	for (uint32_t at = 0; at < p_fn.code.size(); ++at) {
		const auto &in = p_fn.code[at];
		if (terminates(in.op) || in.op == Op::JumpIf || in.op == Op::JumpIfNot) {
			starts.insert(at + 1);
		}
		if (in.op == Op::Jump || in.op == Op::JumpIf || in.op == Op::JumpIfNot) {
			starts.insert(in.op == Op::Jump ? in.a : in.b);
		}
	}
	for (const auto &h : p_fn.handlers) {
		starts.insert({ h.start, h.end, h.target });
	}
	for (const auto &point : p_yields) {
		starts.insert(point.second);
	}
	return { starts.begin(), starts.end() };
}

void solve(std::vector<Block> &p_blocks) {
	std::deque<uint32_t> work;
	std::vector<bool> queued(p_blocks.size(), true);
	for (size_t b = p_blocks.size(); b-- > 0;) {
		work.push_back(static_cast<uint32_t>(b));
	}
	while (!work.empty()) {
		const uint32_t b = work.front();
		work.pop_front();
		queued[b] = false;
		Block &block = p_blocks[b];
		Regs live = block.used;
		for (uint32_t out : block.next) {
			for (uint32_t r : p_blocks[out].live) {
				if (!block.defined.count(r)) {
					live.insert(r);
				}
			}
		}
		// An instruction can throw before its destination was written. Preserve the handler's inputs
		// even across writes in this block; the VM supplies the catch variable itself.
		for (const auto &[out, caught] : block.handlers) {
			for (uint32_t r : p_blocks[out].live) {
				if (r != caught) {
					live.insert(r);
				}
			}
		}
		if (block.live != live) {
			block.live = std::move(live);
			for (uint32_t in : block.predecessors) {
				if (!queued[in]) {
					work.push_back(in);
					queued[in] = true;
				}
			}
		}
	}
}

} // namespace

SequenceSpills sequence_spills(const Function &p_fn, const Yields &p_yields, uint32_t p_first_field, const Yields &p_inner_awaits,
		const std::vector<uint32_t> &p_entries, bool p_capture_initial, bool p_debug) {
	Yields all = p_yields;
	all.insert(all.end(), p_inner_awaits.begin(), p_inner_awaits.end());
	const auto starts = boundaries(p_fn, all, p_entries);
	std::vector<Block> blocks(starts.size() - 1);
	std::vector<uint32_t> containing(p_fn.code.size());
	for (uint32_t b = 0; b < blocks.size(); ++b) {
		for (uint32_t at = starts[b]; at < starts[b + 1]; ++at) {
			containing[at] = b;
			uses(blocks[b], p_fn, p_fn.code[at]);
		}
	}
	for (uint32_t b = 0; b < blocks.size(); ++b) {
		const auto &in = p_fn.code[starts[b + 1] - 1];
		if (in.op == Op::Jump || in.op == Op::JumpIf || in.op == Op::JumpIfNot) {
			blocks[b].next.push_back(containing[in.op == Op::Jump ? in.a : in.b]);
		}
		if (!terminates(in.op) && b + 1 < blocks.size()) {
			blocks[b].next.push_back(b + 1);
		}
		for (const auto &handler : p_fn.handlers) {
			if (starts[b] >= handler.start && starts[b] < handler.end) {
				const uint32_t h = containing[handler.target];
				blocks[b].handlers.emplace_back(h, handler.reg);
				blocks[h].predecessors.push_back(b);
			}
		}
	}
	for (const auto &[at, next] : all) {
		auto &edges = blocks[containing[at]].next;
		edges.push_back(containing[next]); // advance
		edges.push_back(containing[at + 1]); // close
	}
	for (uint32_t b = 0; b < blocks.size(); ++b) {
		for (uint32_t target : blocks[b].next) {
			blocks[target].predecessors.push_back(b);
		}
	}
	solve(blocks);
	SequenceSpills out;
	Regs saved;
	for (const auto &[at, next] : p_yields) {
		Regs live = blocks[containing[next]].live;
		const auto &cleanup = blocks[containing[at + 1]].live;
		live.insert(cleanup.begin(), cleanup.end());
		if (p_debug) {
			for (const Local &local : p_fn.locals) live.insert(local.reg);
		}
		out.yields.emplace_back(live.begin(), live.end());
		saved.insert(live.begin(), live.end());
	}
	for (uint32_t entry : p_entries) {
		const auto &live = blocks[containing[entry]].live;
		out.entries.emplace_back(live.begin(), live.end());
		saved.insert(live.begin(), live.end());
	}
	Regs args;
	for (uint32_t i = 0; i < p_fn.parameters; ++i) {
		args.insert(i);
	}
	for (const auto &in : p_fn.code) {
		if (in.op == Op::Arguments || in.op == Op::ArgMissing) {
			args.insert(in.a);
		}
	}
	for (uint32_t r : args) {
		if (p_capture_initial && (p_debug || blocks[0].live.count(r))) {
			out.initial.push_back(r);
			saved.insert(r);
		}
	}
	out.field.resize(p_fn.registers.size(), NONE);
	for (uint32_t r : saved) {
		out.field[r] = p_first_field++;
	}
	return out;
}

} // namespace ir
} // namespace kas3
