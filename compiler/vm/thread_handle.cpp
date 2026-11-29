#include "thread_handle.h"

#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
#if defined(_WIN32)
#include <process.h>
#include <windows.h>
#endif

namespace kas3 {
namespace vm {

#if defined(_WIN32)
unsigned __stdcall ThreadHandle::enter(void *p_self) {
#else
void *ThreadHandle::enter(void *p_self) {
#endif
	auto *self = static_cast<ThreadHandle *>(p_self);
	self->entry_(self->data_);
	return 0;
}

bool ThreadHandle::start(void (*p_entry)(void *), void *p_data) {
	entry_ = p_entry;
	data_ = p_data;
#if defined(_WIN32)
	handle_ = reinterpret_cast<void *>(_beginthreadex(nullptr, 0, enter, this, 0, nullptr));
	started_ = handle_ != nullptr;
#else
	started_ = pthread_create(&handle_, nullptr, enter, this) == 0;
#endif
	return started_;
}

void ThreadHandle::join() {
	if (!started_) return;
#if defined(_WIN32)
	WaitForSingleObject(handle_, INFINITE);
	CloseHandle(handle_);
#else
	pthread_join(handle_, nullptr);
#endif
	started_ = false;
}

} // namespace vm
} // namespace kas3
#endif
