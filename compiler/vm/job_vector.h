// A job packet owns detached numeric places until its one receiving heap takes them.
#pragma once

#include "fields.h"
#include <cstdlib>
#include <utility>

namespace kas3::vm {

class JobVector {
	void *places_;
	uint32_t klass_, length_, capacity_, id_;

public:
	JobVector(Vector *p_source, uint32_t p_id) : places_(p_source->places), klass_(p_source->klass), length_(p_source->length),
			capacity_(p_source->capacity), id_(p_id) {
		p_source->places = nullptr;
		p_source->length = p_source->capacity = 0;
	}
	JobVector(JobVector &&p_from) noexcept : places_(std::exchange(p_from.places_, nullptr)), klass_(p_from.klass_),
			length_(p_from.length_), capacity_(p_from.capacity_), id_(p_from.id_) {}
	JobVector(const JobVector &) = delete;
	JobVector &operator=(const JobVector &) = delete;
	~JobVector() { std::free(places_); }
	uint32_t id() const { return id_; }
	bool adopt(Vector *p_vector) {
		if (!places_ || p_vector->klass != klass_ || p_vector->places || p_vector->inline_places) return false;
		p_vector->places = places_;
		p_vector->length = length_;
		p_vector->capacity = capacity_;
		places_ = nullptr;
		return true;
	}
};

} // namespace kas3::vm
