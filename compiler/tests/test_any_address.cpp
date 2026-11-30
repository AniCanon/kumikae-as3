// Address bits, numeric tags and host handles cross the generated-code/VM boundary in a Slot.
#include "any.h"
#include "check.h"

#include <cmath>
#include <cstdint>
#include <cstring>

using namespace kas3::vm;

static void check_address(uintptr_t p_address) {
	void *address = reinterpret_cast<void *>(p_address);
	const Slot slots[] = { any::string(static_cast<Str *>(address)), any::object(static_cast<Object *>(address)),
		any::godot_value(address), any::godot_object(address), any::wide(static_cast<Wide *>(address)) };
	const AnyTag kinds[] = { AnyTag::String, AnyTag::Object, AnyTag::Value, AnyTag::Godot, AnyTag::Wide };
	for (size_t i = 0; i < 5; i++) {
		CHECK(any::holds(slots[i]));
		CHECK(!any::is_number(slots[i]));
		CHECK(any::tag(slots[i]) == kinds[i]);
		CHECK_EQ(any::pointer(slots[i]), address);
	}
}

static bool number_words_round_trip() {
	for (uint32_t top = 0; top <= UINT16_MAX; top++) {
		const uint64_t bits = (uint64_t(top) << 48) | 0x1234;
		double number;
		std::memcpy(&number, &bits, sizeof(number));
		const Slot held = any::number(number);
		const double decoded = any::to_number_payload(held);
		const bool ok = any::tag(held) == AnyTag::Number && !any::holds(held) &&
				(std::isnan(number) ? std::isnan(decoded) : std::memcmp(&number, &decoded, sizeof(number)) == 0);
		if (!ok) return false;
	}
	return true;
}

int main() {
	check_address(0x100);
#if defined(__linux__) && !defined(__ANDROID__) && UINTPTR_MAX > UINT32_MAX
	// Vary the high bit independently of the lower bits, including the range also used for ints.
	for (uintptr_t address : { UINT64_C(0x800000000000), UINT64_C(0x8000fffffff0), UINT64_C(0xfffffffffff0) }) {
		check_address(address);
		CHECK(any::can_borrow(reinterpret_cast<void *>(address)));
		CHECK(!any::can_borrow(reinterpret_cast<void *>(address + 8)));
	}
	// Remember the platform's heap tag even when the 48th address bit is set.
	check_address(UINT64_C(0xab00800000000010));
#endif
	CHECK(number_words_round_trip());
	CHECK(any::tag(any::integer(INT32_MIN)) == AnyTag::Int);
	CHECK_EQ(any::to_int_payload(any::integer(INT32_MIN)), INT32_MIN);
	CHECK(any::tag(any::integer(INT32_MAX)) == AnyTag::Int);
	return check::finish();
}
