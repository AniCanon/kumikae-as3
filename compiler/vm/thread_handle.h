// Creating a worker can fail when the OS has no threads available. The VM is built without exceptions.
#pragma once

#if !defined(__EMSCRIPTEN__) || defined(__EMSCRIPTEN_PTHREADS__)
#if !defined(_WIN32)
#include <pthread.h>
#endif

namespace kas3 {
namespace vm {

class ThreadHandle {
	void (*entry_)(void *) = nullptr;
	void *data_ = nullptr;
#if defined(_WIN32)
	void *handle_ = nullptr;
	static unsigned __stdcall enter(void *p_self);
#else
	pthread_t handle_{};
	static void *enter(void *p_self);
#endif
	bool started_ = false;

public:
	ThreadHandle() = default;
	ThreadHandle(const ThreadHandle &) = delete;
	ThreadHandle &operator=(const ThreadHandle &) = delete;
	bool start(void (*p_entry)(void *), void *p_data);
	void join();
};

} // namespace vm
} // namespace kas3
#endif
