// Audited Godot 4.7 worker operations. The checker uses the AS3 names, the isolated host the engine names.
#pragma once

#include <string_view>

namespace kas3::worker_api {

inline constexpr std::string_view singletons[] = { "Time", "OS", "Marshalls", "Geometry2D", "Geometry3D", "ResourceLoader" };
inline constexpr std::string_view packed_types[] = { "PackedByteArray", "PackedInt32Array", "PackedInt64Array",
	"PackedFloat32Array", "PackedFloat64Array", "PackedStringArray", "PackedVector2Array", "PackedVector3Array",
	"PackedVector4Array", "PackedColorArray" };

template <size_t N>
constexpr bool contains(const std::string_view (&p_names)[N], std::string_view p_name) {
	for (auto name : p_names) if (name == p_name) return true;
	return false;
}

struct Method {
	std::string_view type, as3, engine;
};

inline constexpr Method methods[] = {
	{ "Time", "getTicksMsec", "get_ticks_msec" }, { "Time", "getTicksUsec", "get_ticks_usec" },
	{ "OS", "getProcessorCount", "get_processor_count" },
	{ "Marshalls", "utf8ToBase64", "utf8_to_base64" }, { "Marshalls", "base64ToUTF8", "base64_to_utf8" },
	{ "Marshalls", "rawToBase64", "raw_to_base64" }, { "Marshalls", "base64ToRaw", "base64_to_raw" },
	{ "Geometry2D", "isPointInCircle", "is_point_in_circle" },
	{ "Geometry2D", "getClosestPointToSegment", "get_closest_point_to_segment" },
	{ "Geometry3D", "getClosestPointToSegment", "get_closest_point_to_segment" },
	{ "ResourceLoader", "hasCached", "has_cached" },
	{ "FileAccess", "fileExists", "file_exists" }, { "DirAccess", "dirExistsAbsolute", "dir_exists_absolute" }
};

constexpr bool allows(std::string_view p_type, std::string_view p_name, bool p_engine) {
	for (const auto &m : methods) if (m.type == p_type && (p_engine ? m.engine : m.as3) == p_name) return true;
	return false;
}

constexpr bool resource(std::string_view p_type) {
	return p_type == "Image" || p_type == "AStar2D";
}

constexpr bool instance_method(std::string_view p_type, std::string_view p_name) {
	constexpr std::string_view image[] = { "fill", "set_pixel", "get_pixel", "get_instance_id", "get_width", "get_height" };
	constexpr std::string_view graph[] = { "add_point", "connect_points", "has_point", "get_instance_id",
		"get_point_position", "get_point_count", "get_id_path", "get_point_path" };
	constexpr std::string_view packed[] = { "size", "is_empty", "resize", "get", "set", "push_back", "append", "duplicate", "clear", "fill" };
	if (p_type == "AStar2D") return contains(graph, p_name);
	if (p_type == "Image") return contains(image, p_name);
	if (contains(packed_types, p_type)) return contains(packed, p_name);
	return (p_type == "Vector2" || p_type == "Vector3") && p_name == "length";
}

constexpr bool component(std::string_view p_type, std::string_view p_name) {
	return ((p_type == "Vector2" || p_type == "Vector3") && (p_name == "x" || p_name == "y")) ||
			(p_type == "Vector3" && p_name == "z") ||
			(p_type == "Color" && (p_name == "r" || p_name == "g" || p_name == "b" || p_name == "a"));
}

constexpr bool value(std::string_view p_type) {
	return p_type == "Vector2" || p_type == "Vector3" || p_type == "Color" || contains(packed_types, p_type);
}

} // namespace kas3::worker_api
