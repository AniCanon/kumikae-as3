#include "parallel_loop.h"
#include "parallel_numbers.h"

#include "interpreter.h"
#include "jobs.h"
#include "async_protocol.h"
#include "thread_handle.h"
#include "work_pool.h"
#include "worker_memory.h"

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>

namespace kas3 {
namespace vm {
namespace {

struct Range {
	const ParallelCapture &environment;
	const std::optional<ParallelNumbers> &numbers;
	uint32_t function;
	int32_t count;
	int32_t chunk;
	std::atomic<int64_t> next{ 0 };
	std::atomic<bool> failed{ false };
	std::string error;

	void fail(std::string p_error) {
		if (!failed.exchange(true)) error = std::move(p_error);
	}
};

class Context final : public Output {
	Interpreter vm_;
	std::string error_;
	void print(std::string_view p_text) override { StandaloneOutput{}.print(p_text); }
	void error(std::string_view p_text) override { error_ = p_text; }

public:
	Context(const ir::Module &p_module, uint32_t p_timeout) : vm_(p_module, *this) {
		vm_.set_time_limit(p_timeout ? p_timeout : Interpreter::FLASH_TIME_LIMIT);
		vm_.start_isolated(nullptr);
	}
	void run(Range &p_range) {
		const auto &fn = vm_.module().functions[p_range.function];
		Slot args[2], result;
		args[0].p = p_range.numbers ? nullptr : restore_environment(vm_.heap(), p_range.environment);
		if (!p_range.numbers && p_range.environment.klass != ir::NONE && !args[0].p) {
			p_range.fail("Could not copy the parallel closure's environment.");
			return;
		}
		const bool bound = !fn.is_static;
		args[1].bits = result.bits = 0;
		while (!p_range.failed.load(std::memory_order_relaxed)) {
			const int64_t start = p_range.next.fetch_add(p_range.chunk, std::memory_order_relaxed);
			if (start >= p_range.count) break;
			const auto end = std::min<int64_t>(p_range.count, start + p_range.chunk);
			if (p_range.numbers) {
				p_range.numbers->run(static_cast<uint32_t>(start), static_cast<uint32_t>(end));
				continue;
			}
			for (int64_t i = start; i < end; ++i) {
				args[1].i = static_cast<int32_t>(i);
				vm_.set_parallel_index(args[1].i);
				if (!vm_.call_function(p_range.function, args + !bound, bound ? 2 : 1, &result)) {
					p_range.fail(error_.empty() ? "The parallel loop body failed." : error_);
					break;
				}
			}
		}
		if (args[0].p) vm_.release_object(static_cast<Object *>(args[0].p));
	}
};

} // namespace

struct ParallelLoop::Team {
	const ir::Module &module;
	uint32_t timeout;
	std::unique_ptr<Context> serial;
	WorkPool *pool;
	struct PoolContext {
		WorkerMemory memory;
		std::unique_ptr<Context> vm;
		~PoolContext() { WorkerMemory::Scope scope(memory); vm.reset(); }
	};
	std::deque<PoolContext> contexts;
	struct Group { Team &team; Range &range; };
	static void run_group(void *p_data, uint32_t p_index) {
		auto &group = *static_cast<Group *>(p_data);
		auto &team = group.team;
		auto &context = team.contexts[p_index];
		WorkerMemory::Scope scope(context.memory);
		if (!context.vm) context.vm = std::make_unique<Context>(team.module, team.timeout);
		context.vm->run(group.range);
	}
#if !defined(__EMSCRIPTEN__)
	std::mutex mutex;
	std::condition_variable work, done;
	Range *range = nullptr;
	uint64_t generation = 0;
	unsigned active = 0;
	bool stopping = false;
	std::vector<std::unique_ptr<ThreadHandle>> threads;

	static void run_lane(void *p_team) {
		auto &team = *static_cast<Team *>(p_team);
		Context context(team.module, team.timeout);
		uint64_t seen = 0;
		for (;;) {
			std::unique_lock<std::mutex> lock(team.mutex);
			team.work.wait(lock, [&] { return team.stopping || team.generation != seen; });
			if (team.stopping) return;
			seen = team.generation;
			Range *current = team.range;
			lock.unlock();
			context.run(*current);
			lock.lock();
			if (--team.active == 0) team.done.notify_one();
		}
	}

	void start() {
		const unsigned cpus = std::thread::hardware_concurrency();
		const unsigned wanted = std::min(4u, cpus > 1 ? cpus - 1 : 1u);
		for (unsigned i = 0; i < wanted; ++i) {
			auto thread = std::make_unique<ThreadHandle>();
			if (!thread->start(run_lane, this)) break;
			threads.push_back(std::move(thread));
		}
	}
	~Team() {
		{
			std::lock_guard<std::mutex> lock(mutex);
			stopping = true;
		}
		work.notify_all();
		for (auto &thread : threads) thread->join();
	}
#endif
	Team(const ir::Module &p_module, uint32_t p_timeout, WorkPool *p_pool) : module(p_module), timeout(p_timeout), pool(p_pool) {}
};

ParallelLoop::ParallelLoop(const ir::Module &p_module, uint32_t p_timeout, WorkPool *p_pool) : team_(std::make_unique<Team>(p_module, p_timeout, p_pool)) {}
ParallelLoop::~ParallelLoop() = default;

std::string ParallelLoop::run(uint32_t p_function, int32_t p_count, const ParallelCapture &p_environment) {
	auto numbers = ParallelNumbers::prepare(team_->module, team_->module.functions[p_function], p_environment, p_count);
	Range range{ p_environment, numbers, p_function, p_count, p_count, 0, false, {} };
	const auto group_capacity = team_->pool ? team_->pool->group_capacity() : 0u;
	if (group_capacity && p_count > 1) {
		const auto count = std::min(static_cast<uint32_t>(p_count), group_capacity);
		if (team_->contexts.size() < count) team_->contexts.resize(count);
		range.chunk = std::max(1, p_count / static_cast<int32_t>(count * 4));
		Team::Group group{ *team_, range };
		return team_->pool->group(Team::run_group, &group, count) ? range.error : "Could not schedule the parallel loop.";
	}
#if !defined(__EMSCRIPTEN__)
	if (!team_->pool && p_count > 1 && team_->threads.empty()) team_->start();
	if (!team_->threads.empty()) {
		std::unique_lock<std::mutex> lock(team_->mutex);
		team_->active = static_cast<unsigned>(team_->threads.size());
		range.chunk = std::max(1, p_count / static_cast<int32_t>(team_->active * 4));
		team_->range = &range;
		++team_->generation;
		team_->work.notify_all();
		team_->done.wait(lock, [&] { return team_->active == 0; });
		team_->range = nullptr;
		return range.error;
	}
#endif
	if (!team_->serial) team_->serial = std::make_unique<Context>(team_->module, team_->timeout);
	team_->serial->run(range);
	return range.error;
}

void Interpreter::parallel_each(int32_t p_count, Object *p_body, Object *p_task) {
	if (isolated_ || p_count < 0 || !p_body || p_body->klass != module_.function_class) {
		raise(module_.type_error_class, "Parallel.each requires a nonnegative count and an indexed body on the game thread.");
		return;
	}
	const auto index = own_field(p_body, ir::FUNCTION_INDEX).u;
	if (index >= module_.functions.size() || !matches_callback(module_.functions[index], ir::Kind::Void, 1, [](size_t) { return ir::Kind::I32; })) {
		raise(module_.type_error_class, "The parallel body must accept one int and return void.");
		return;
	}
	if (p_task) {
		const auto &klass = module_.classes[p_task->klass];
		if (klass.name != "Task" || klass.fields.size() <= ir::async_protocol::ERROR || klass.fields[0].name != "$status") {
			raise(module_.type_error_class, "Parallel.eachAsync requires a Task.");
			return;
		}
		if (!p_count) { settle_task(p_task, false, {}); return; }
		if (!jobs_) jobs_ = std::make_unique<Jobs>(*this);
		if (!jobs_->parallel(p_task, p_body, static_cast<uint32_t>(p_count))) out_of_memory();
		return;
	}
	if (p_count == 0) return;
	if (!parallel_) parallel_ = std::make_unique<ParallelLoop>(worker_module(), time_limit(), host_.source.work_pool());
	auto env = capture_environment(module_, static_cast<Object *>(own_field(p_body, ir::FUNCTION_FIRST).p));
	const std::string error = parallel_->run(index, p_count, env);
	if (!error.empty()) raise(module_.error_class, error);
}

} // namespace vm
} // namespace kas3
