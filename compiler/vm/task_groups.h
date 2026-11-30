// Event-driven joins. A pending child names only the joins interested in its completion.
#pragma once

#include "runtime.h"

#include <deque>
#include <unordered_map>
#include <vector>

namespace kas3 {
namespace vm {

class Interpreter;
class TaskScheduler;

class TaskGroups {
	friend class Reload;
	struct Group {
		std::vector<Object *> children;
		Vector *values;
		uint32_t remaining;
		bool first;
	};
	struct Interest {
		Object *group;
		uint32_t index;
	};
	// The common case is one join observing a child. Only shared/duplicate children need a list.
	struct Interests {
		Interest first{};
		std::vector<Interest> additional;
		void add(Interest p_interest);
		bool remove(Object *p_group);
		template <class Visit> void each(Visit p_visit) const {
			if (first.group) p_visit(first);
			for (const auto &watch : additional) p_visit(watch);
		}
	};
	Interpreter &vm_;
	TaskScheduler &scheduler_;
	std::unordered_map<Object *, Group> groups_;
	std::unordered_map<Object *, Interests> interests_;
	std::deque<Object *> notifications_;
	bool delivering_ = false;

	void release(Object *p_task, Group &p_group);
	void receive(Object *p_task, uint32_t p_index);

public:
	TaskGroups(Interpreter &p_vm, TaskScheduler &p_scheduler) : vm_(p_vm), scheduler_(p_scheduler) {}
	~TaskGroups();
	bool start(Object *p_task, Vector *p_tasks, bool p_first);
	bool contains(Object *p_task) const { return groups_.count(p_task) != 0; }
	void notify(Object *p_child);
	void cancel(Object *p_task);
};

} // namespace vm
} // namespace kas3
