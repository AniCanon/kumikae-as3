// This is a value snapshot, never Godot's object serialization. Decoding cannot load a resource or a script.
#include "godot_host.h"
#include "handles.h"
#include "../godot/worker_api.h"

#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

using namespace godot;

namespace kas3 {
namespace {

enum Tag : uint8_t { VECTOR2 = 1, COLOR, RGBA8_IMAGE, PACKED_VALUE };

void append_integer(std::vector<uint8_t> &r_bytes, uint64_t p_number, unsigned p_width) {
	for (unsigned i = 0; i < p_width; ++i) r_bytes.push_back(static_cast<uint8_t>(p_number >> (8 * i)));
}

uint64_t integer(const uint8_t *p_data, unsigned p_width) {
	uint64_t number = 0;
	for (unsigned i = 0; i < p_width; ++i) number |= static_cast<uint64_t>(p_data[i]) << (8 * i);
	return number;
}

void append_real(std::vector<uint8_t> &r_bytes, double p_number) {
	uint64_t bits;
	std::memcpy(&bits, &p_number, sizeof(bits));
	append_integer(r_bytes, bits, sizeof(bits));
}

double real(const uint8_t *p_data) {
	const uint64_t bits = integer(p_data, sizeof(double));
	double number;
	std::memcpy(&number, &bits, sizeof(number));
	return number;
}

bool packed_value(Variant::Type p_type) {
	return p_type == Variant::VECTOR3 || worker_api::contains(worker_api::packed_types, value_name(p_type));
}

// Godot writes the type, flags and element count as little-endian words. Validate the leaf type
// before invoking its decoder: no nested variant, resource, object or callable can reach it.
bool unpack_value(const uint8_t *p_data, size_t p_size, void *&r_handle) {
	if (p_size < 8 || p_size > INT32_MAX) return false;
	const uint64_t header = integer(p_data, 4);
	if ((header & ~uint64_t(0x100ff)) != 0 || (header & 0xff) >= Variant::VARIANT_MAX) return false;
	const auto type = static_cast<Variant::Type>(header & 0xff);
	if (!packed_value(type)) return false;
	if (type == Variant::PACKED_STRING_ARRAY && integer(p_data + 4, 4) > (p_size - 8) / 4) return false;
	PackedByteArray bytes;
	if (bytes.resize(static_cast<int64_t>(p_size)) != OK) return false;
	std::memcpy(bytes.ptrw(), p_data, p_size);
	const Variant value = UtilityFunctions::bytes_to_var(bytes);
	if (value.get_type() != type) return false;
	r_handle = make_handle(value);
	return true;
}

} // namespace

bool GodotHost::pack_worker_value(ir::Kind p_kind, void *p_handle, std::vector<uint8_t> &r_bytes) {
	const auto &value = *static_cast<const Variant *>(p_handle);
	if (p_kind == ir::Kind::Val && value.get_type() == Variant::VECTOR2) {
		const Vector2 v = value;
		r_bytes.push_back(VECTOR2);
		append_real(r_bytes, v.x);
		append_real(r_bytes, v.y);
		return true;
	}
	if (p_kind == ir::Kind::Val && value.get_type() == Variant::COLOR) {
		const Color v = value;
		r_bytes.push_back(COLOR);
		for (float channel : { v.r, v.g, v.b, v.a }) append_real(r_bytes, channel);
		return true;
	}
	if (p_kind == ir::Kind::Val && packed_value(value.get_type())) {
		const auto bytes = UtilityFunctions::var_to_bytes(value);
		if (bytes.is_empty()) return false;
		r_bytes.push_back(PACKED_VALUE);
		r_bytes.insert(r_bytes.end(), bytes.ptr(), bytes.ptr() + bytes.size());
		return true;
	}
	if (p_kind != ir::Kind::Ref || value.get_type() != Variant::OBJECT) return false;
	const Image *image = Object::cast_to<Image>(value.get_validated_object());
	if (!image || image->is_empty() || image->has_mipmaps() || image->get_format() != Image::FORMAT_RGBA8) return false;
	const PackedByteArray pixels = image->get_data();
	r_bytes.push_back(RGBA8_IMAGE);
	append_integer(r_bytes, image->get_width(), 4);
	append_integer(r_bytes, image->get_height(), 4);
	r_bytes.insert(r_bytes.end(), pixels.ptr(), pixels.ptr() + pixels.size());
	return true;
}

bool GodotHost::unpack_worker_value(ir::Kind p_kind, const uint8_t *p_data, size_t p_size, void *&r_handle) {
	if (!p_size) return false;
	if (p_kind == ir::Kind::Val && p_size == 17 && *p_data == VECTOR2) {
		r_handle = make_handle(Vector2(real(p_data + 1), real(p_data + 9)));
		return true;
	}
	if (p_kind == ir::Kind::Val && p_size == 33 && *p_data == COLOR) {
		r_handle = make_handle(Color(real(p_data + 1), real(p_data + 9), real(p_data + 17), real(p_data + 25)));
		return true;
	}
	if (p_kind == ir::Kind::Val && *p_data == PACKED_VALUE) return unpack_value(p_data + 1, p_size - 1, r_handle);
	if (p_kind != ir::Kind::Ref || p_size < 9 || *p_data != RGBA8_IMAGE) return false;
	const uint64_t width = integer(p_data + 1, 4), height = integer(p_data + 5, 4);
	if (!width || !height || width > Image::MAX_WIDTH || height > Image::MAX_HEIGHT || width * height * 4 != p_size - 9) return false;
	PackedByteArray pixels;
	if (pixels.resize(static_cast<int64_t>(p_size - 9)) != OK) return false;
	std::memcpy(pixels.ptrw(), p_data + 9, p_size - 9);
	const Ref<Image> image = Image::create_from_data(width, height, false, Image::FORMAT_RGBA8, pixels);
	if (image.is_null()) return false;
	r_handle = make_handle(image);
	return true;
}

} // namespace kas3
