#include "debug_expression.h"

#include "any.h"
#include "interpreter.h"
#include "json.h"
#include "lower.h"
#include "parser.h"

#include <array>
#include <cmath>
#include <cstdio>

namespace kas3 {
namespace {

constexpr size_t WATCH_INPUT_BYTES = 128 * 1024;
constexpr int MAX_NODES = 256;
constexpr int MAX_DEPTH = 64;

bool scalar_name(std::string_view p_name) {
	return p_name == "undefined" || p_name == "NaN" || p_name == "Infinity";
}

bool primitive_cast(std::string_view p_name) {
	return p_name == "Boolean" || p_name == "Number" || p_name == "int" || p_name == "uint" ||
			p_name == "String" || p_name == "Int64" || p_name == "byte" || p_name == "float";
}

class Watch {
	int remaining_ = MAX_NODES;
	bool scalar_;
	std::string error_;

	Json refuse(const char *p_message) {
		if (error_.empty()) error_ = p_message;
		return {};
	}

	Json call(const Call &p_call, int p_depth) {
		if (p_call.callee->kind == NodeKind::Name && p_call.arguments.count == 1) {
			const auto name = static_cast<const Name *>(p_call.callee)->text;
			if (primitive_cast(name)) {
				return Json::array().push("cast").push(name).push(plan(p_call.arguments[0], p_depth + 1));
			}
		}
		if (!scalar_ && p_call.callee->kind == NodeKind::Member && p_call.arguments.count <= 8) {
			const auto &member = *static_cast<const Member *>(p_call.callee);
			Json args = Json::array();
			for (const auto *arg : p_call.arguments) args.push(plan(arg, p_depth + 1));
			return Json::array().push("call").push(plan(member.object, p_depth + 1)).push(member.name).push(std::move(args));
		}
		return refuse("A watch can call a supported read-only engine query or a primitive conversion.");
	}

public:
	explicit Watch(bool p_scalar) : scalar_(p_scalar) {}
	const std::string &error() const { return error_; }

	Json plan(const Expr *p_expr, int p_depth = 0) {
		if (!error_.empty()) return {};
		if (--remaining_ < 0 || p_depth > MAX_DEPTH) return refuse("The watch expression is too complex.");
		switch (p_expr->kind) {
			case NodeKind::NumberLit: return Json::array().push("literal").push(static_cast<const NumberLit *>(p_expr)->text);
			case NodeKind::StringLit: return Json::array().push("literal").push(static_cast<const StringLit *>(p_expr)->text);
			case NodeKind::BoolLit: return Json::array().push("literal").push(static_cast<const BoolLit *>(p_expr)->value ? "true" : "false");
			case NodeKind::NullLit: return Json::array().push("literal").push("null");
			case NodeKind::ThisExpr:
				if (!scalar_) return Json::array().push("name").push("this");
				break;
			case NodeKind::Name: {
				const auto name = static_cast<const Name *>(p_expr)->text;
				if (scalar_name(name)) return Json::array().push("literal").push(name);
				if (!scalar_) return Json::array().push("name").push(name);
				break;
			}
			case NodeKind::Member: {
				const auto &member = *static_cast<const Member *>(p_expr);
				if (!scalar_) return Json::array().push("member").push(plan(member.object, p_depth + 1)).push(member.name);
				break;
			}
			case NodeKind::Index: {
				const auto &index = *static_cast<const Index *>(p_expr);
				if (!scalar_) return Json::array().push("index").push(plan(index.object, p_depth + 1)).push(plan(index.index, p_depth + 1));
				break;
			}
			case NodeKind::Unary: {
				const auto &unary = *static_cast<const Unary *>(p_expr);
				if (unary.op == TokenKind::PlusPlus || unary.op == TokenKind::MinusMinus || unary.op == TokenKind::KwDelete) break;
				return Json::array().push("unary").push(token_kind_spelling(unary.op)).push(plan(unary.operand, p_depth + 1));
			}
			case NodeKind::Binary: {
				const auto &binary = *static_cast<const Binary *>(p_expr);
				if (binary.op == TokenKind::Comma || binary.op == TokenKind::KwIs || binary.op == TokenKind::KwAs ||
						binary.op == TokenKind::KwIn || binary.op == TokenKind::KwInstanceof) break;
				return Json::array().push("binary").push(token_kind_spelling(binary.op)).push(plan(binary.left, p_depth + 1)).push(plan(binary.right, p_depth + 1));
			}
			case NodeKind::Conditional: {
				const auto &choice = *static_cast<const Conditional *>(p_expr);
				return Json::array().push("choose").push(plan(choice.condition, p_depth + 1)).push(plan(choice.then_value, p_depth + 1)).push(plan(choice.else_value, p_depth + 1));
			}
			case NodeKind::Call: return call(*static_cast<const Call *>(p_expr), p_depth);
			default: break;
		}
		return refuse("Unsupported watch expression. Use a read-only expression or change a variable with Set Value.");
	}
};

int calculate(const std::string &p_expression) {
	Compilation compilation;
	Unit *unit = compilation.add("Watch.as", "package { public class Watch { public var result:*; public function Watch() { var value:* = (\n" +
			p_expression + "\n); result = value; } } }");
	compilation.check();
	ir::Module module;
	if (compilation.has_errors() || !ir::lower(compilation, &module)) {
		std::fputs(compilation.format_diagnostics().c_str(), stderr);
		return 1;
	}
	vm::StandaloneOutput output;
	vm::Interpreter vm(module, output);
	if (!vm.start() || unit->typed.empty()) return 1;
	vm::Object *object = vm.construct(module.entry_class);
	if (!object) return 1;
	vm::Slot result;
	std::optional<std::string> text;
	if (vm.get_field(object, "result", &result)) {
		text = vm::any::text(result);
		if (vm::any::tag(result) == vm::AnyTag::Number && text == "0" && std::signbit(vm::any::to_number_payload(result))) text = "-0";
	}
	vm.release_object(object);
	if (!text) return 1;
	std::puts(write_json(Json::object().set("type", compilation.type_name(unit->typed.front().type)).set("value", *text)).c_str());
	return 0;
}

} // namespace

int debug_expression(bool p_calculate) {
	std::string input;
	std::array<char, 4096> buffer;
	while (size_t got = std::fread(buffer.data(), 1, buffer.size(), stdin)) {
		if (input.size() + got > WATCH_INPUT_BYTES) {
			std::fputs("The watch expression is too large.\n", stderr);
			return 1;
		}
		input.append(buffer.data(), got);
	}
	Source source("watch", std::move(input));
	Arena arena;
	Diagnostics diagnostics;
	Parser parser(source, arena, diagnostics);
	const Expr *expr = parser.parse_single_expression();
	if (diagnostics.has_errors()) {
		std::fputs(diagnostics.format(source).c_str(), stderr);
		return 1;
	}
	Watch watch(p_calculate);
	Json plan = watch.plan(expr);
	if (!watch.error().empty()) {
		std::fprintf(stderr, "%s\n", watch.error().c_str());
		return 1;
	}
	if (p_calculate) return calculate(source.text());
	std::puts(write_json(plan).c_str());
	return 0;
}

} // namespace kas3
