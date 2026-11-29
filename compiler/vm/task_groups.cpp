#include "task_groups.h"

#include "async_protocol.h"
#include "interpreter.h"
#include "task_scheduler.h"

#include <algorithm>

namespace kas3 {
namespace vm {

using namespace ir::async_protocol;

void TaskGroups::Interests::add(Interest p_interest) {
	if (!first.group) first = p_interest;
	else additional.push_back(p_interest);
}

bool TaskGroups::Interests::remove(Object *p_group) {
	additional.erase(std::remove_if(additional.begin(), additional.end(), [&](const Interest &i) { return i.group == p_group; }), additional.end());
	if (first.group == p_group) {
		if (additional.empty()) return true;
		first = additional.front();
		additional.erase(additional.begin());
	}
	return false;
}

TaskGroups::~TaskGroups() {
	for (auto &[task, group] : groups_) {
		release(task, group);
	}
}

void TaskGroups::release(Object *p_task, Group &p_group) {
	for (Object *child : p_group.children) {
		// A successful all() received every registration already. Cancelled, failed and first()
		// joins can still have pending children that the other joins must continue to observe.
		if (p_group.remaining) {
			auto entry = interests_.find(child);
			if (entry != interests_.end() && entry->second.remove(p_task)) interests_.erase(entry);
		}
		vm_.release_object(child);
	}
	if (p_group.values) vm_.release_object(p_group.values);
	vm_.release_object(p_task);
}

bool TaskGroups::start(Object *p_task, Vector *p_tasks, bool p_first) {
	const auto &classes = vm_.module().classes;
	if (!p_tasks || classes[p_tasks->klass].element != ir::Kind::Obj || (p_first && !p_tasks->length)) return false;
	const auto &result = classes[p_task->klass].fields[RESULT];
	const bool empty = !p_first && result.kind == ir::Kind::Any;
	if (p_first ? result.kind != ir::Kind::I32 : !empty && result.klass >= classes.size()) return false;
	std::vector<Object *> children;
	children.reserve(p_tasks->length);
	for (uint32_t i = 0; i < p_tasks->length; ++i) {
		auto *child = static_cast<Object *>(place(p_tasks, i).p);
		if (!child || classes[child->klass].fields.size() <= ERROR ||
				classes[child->klass].fields[STATUS].name != "$status") return false;
		if (!p_first && !empty && classes[child->klass].fields[RESULT].kind != classes[result.klass].element) return false;
		children.push_back(child);
	}
	Vector *values = p_first || empty ? nullptr : vector_new(vm_.library_, result.klass, p_tasks->length, false);
	if (!values && !p_first && !empty) return false;
	if (children.empty()) {
		Slot out{};
		out.p = values;
		scheduler_.settle(p_task, false, out);
		if (values) vm_.release_object(values);
		return true;
	}
	retain(p_task);
	auto &group = groups_.emplace(p_task, Group{ std::move(children), values, p_tasks->length, p_first }).first->second;
	std::vector<uint32_t> completed;
	for (uint32_t i = 0; i < group.children.size(); ++i) {
		Object *child = group.children[i];
		retain(child);
		if (own_field(child, STATUS).i == PENDING) interests_[child].add({ p_task, i });
		else completed.push_back(i);
	}
	if (p_first && !completed.empty()) {
		const uint32_t winner = *std::min_element(completed.begin(), completed.end(), [&](uint32_t a, uint32_t b) {
			return scheduler_.order(group.children[a]) < scheduler_.order(group.children[b]);
		});
		receive(p_task, winner);
	} else {
		for (uint32_t index : completed) receive(p_task, index);
	}
	return true;
}

void TaskGroups::receive(Object *p_task, uint32_t p_index) {
	auto it = groups_.find(p_task);
	if (it == groups_.end()) return;
	Group &group = it->second;
	Object *child = group.children[p_index];
	const bool failed = !group.first && own_field(child, STATUS).i == FAILED;
	Slot result{};
	if (group.first) {
		result.i = static_cast<int32_t>(p_index);
	} else if (failed) {
		scheduler_.observed(child);
		result = own_field(child, ERROR);
		scheduler_.inherit_failure(p_task, child, result);
		for (Object *other : group.children) scheduler_.cancel(other);
	} else {
		if (group.values && !write_element(vm_.library_, group.values, p_index, own_field(child, RESULT))) return;
		if (--group.remaining) return;
		result.p = group.values;
	}
	scheduler_.settle(p_task, failed, result);
	release(p_task, group);
	groups_.erase(it);
}

void TaskGroups::notify(Object *p_child) {
	if (delivering_) {
		if (interests_.count(p_child)) {
			retain(p_child);
			notifications_.push_back(p_child);
		}
		return;
	}
	auto entry = interests_.extract(p_child);
	if (!entry) return;
	delivering_ = true;
	retain(p_child);
	for (;;) {
		if (entry) entry.mapped().each([&](const Interest &watch) { receive(watch.group, watch.index); });
		vm_.release_object(p_child);
		if (notifications_.empty()) break;
		p_child = notifications_.front();
		notifications_.pop_front();
		entry = interests_.extract(p_child);
	}
	delivering_ = false;
}

void TaskGroups::cancel(Object *p_task) {
	auto it = groups_.find(p_task);
	if (it == groups_.end()) return;
	for (Object *child : it->second.children) scheduler_.cancel(child);
	release(p_task, it->second);
	groups_.erase(it);
}

} // namespace vm
} // namespace kas3
