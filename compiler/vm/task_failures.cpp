#include "task_failures.h"

namespace kas3::vm {

const AsyncFailure *TaskFailures::trace(Object *p_task, Object *p_error) const {
	auto reader = traces.find(p_task);
	if (reader == traces.end()) return nullptr;
	auto found = reader->second.find(p_error);
	return found == reader->second.end() ? nullptr : &found->second;
}

void TaskFailures::record(Object *p_task, Object *p_error, AsyncFailure p_report) {
	traces[p_task][p_error] = std::move(p_report);
	readers[p_error].insert(p_task);
}

std::optional<TaskFailures::Cleanup> TaskFailures::take_cleanup(Object *p_frame, uint32_t p_register) {
	auto frame = cleanups.find(p_frame);
	if (frame == cleanups.end()) return {};
	auto saved = frame->second.extract(p_register);
	if (frame->second.empty()) cleanups.erase(frame);
	if (!saved) return {};
	return std::move(saved.mapped());
}

void TaskFailures::released(Object *p_object) {
	cleanups.erase(p_object);
	causes.erase(p_object);
	auto failed = pending.extract(p_object);
	if (failed) {
		const auto &report = failed.mapped();
		if (report.line > 0) output.error_at(report.trace, report.function, report.file, report.line);
		else output.error(report.trace);
	}
	auto owned = traces.extract(p_object);
	if (owned) {
		for (const auto &entry : owned.mapped()) {
			auto watchers = readers.find(entry.first);
			watchers->second.erase(p_object);
			if (watchers->second.empty()) readers.erase(watchers);
		}
	}
	auto watchers = readers.extract(p_object);
	if (watchers) {
		for (auto *reader : watchers.mapped()) {
			auto entry = traces.find(reader);
			entry->second.erase(p_object);
			if (entry->second.empty()) traces.erase(entry);
		}
	}
}

} // namespace kas3::vm
