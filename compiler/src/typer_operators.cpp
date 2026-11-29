#include "typer.h"

#include "builtins.h"

namespace kas3 {

const Type *Typer::unary(Unary *p_unary) {
	const Type *operand = expression(p_unary->operand);
	operand = operand == object_ ? any_ : operand; // As in arithmetic().
	if (p_unary->op == TokenKind::Minus || p_unary->op == TokenKind::Plus) {
		if (const Type *result = described_unary(p_unary->op, operand, p_unary->offset)) {
			return result;
		}
	}
	switch (p_unary->op) {
		case TokenKind::Bang:
		case TokenKind::KwDelete:
			return boolean_;
		case TokenKind::KwTypeof:
			return string_;
		case TokenKind::KwVoid:
			return any_;
		case TokenKind::Tilde:
			if (never_operator(p_unary->op, operand, p_unary->offset)) {
				return unknown_;
			}
			return operand == int64_ ? int64_ : (primitive(operand) ? int_ : unknown_);
		case TokenKind::PlusPlus:
		case TokenKind::MinusMinus:
			if (never_operator(p_unary->op, operand, p_unary->offset)) {
				return unknown_;
			}
			written(p_unary->operand);
			return numeric(operand) ? operand : (primitive(operand) ? number_ : unknown_);
		case TokenKind::Minus:
			if (p_unary->operand && p_unary->operand->kind == NodeKind::NumberLit) {
				// `-1` is an int, and so is -2147483648, whose digits alone are not.
				// Not -0: an int has no negative zero.
				unsigned long long value = 0;
				if (whole_value(static_cast<NumberLit *>(p_unary->operand), &value) && value > 0 &&
						value <= 2147483648ull) {
					return int_;
				}
			}
			if (operand->kind == Type::Any) {
				return any_; // A Number, or what Godot's own `-` gives for one of Godot's values, decided when it runs.
			}
			return operand == int64_ || operand == float_ ? operand : (primitive(operand) ? number_ : unknown_);
		case TokenKind::Plus:
			return operand == int64_ || operand == float_ ? operand : (primitive(operand) ? number_ : unknown_);
		default:
			return unknown_;
	}
}

const Type *Typer::object_arithmetic(TokenKind p_op, const Type *p_left, const Type *p_right) {
	// An object of AS3's (a Date, a vector, a class of the program) is made a primitive as the line runs,
	// by its valueOf() or its text: beside `+` a String or a Number, decided then; with `-`, `*`, `/`
	// and `%` a Number.
	const auto as3_object = [&](const Type *p_type) {
		return !primitive(p_type) && (p_type->vector_or_fixed_array() ||
				(p_type->kind == Type::Instance && p_type->symbol && p_type->symbol->unit && p_type->symbol->unit->source.path() != GODOT_DECLARATIONS_PATH));
	};
	if ((as3_object(p_left) || as3_object(p_right)) && (primitive(p_left) || as3_object(p_left)) && (primitive(p_right) || as3_object(p_right))) {
		switch (p_op) {
			case TokenKind::Plus:
			case TokenKind::PlusAssign:
				return any_;
			case TokenKind::Minus:
			case TokenKind::MinusAssign:
			case TokenKind::Star:
			case TokenKind::StarAssign:
			case TokenKind::Slash:
			case TokenKind::SlashAssign:
			case TokenKind::Percent:
			case TokenKind::PercentAssign:
				return number_;
			default:
				break;
		}
	}
	return nullptr;
}

// Arithmetic with an Int64, or null where its rules are a Number's.
const Type *Typer::int64_arithmetic(TokenKind p_op, const Type *p_left, const Type *p_right) {
	// A shift is as wide as what is shifted: an Int64 count shifts an int by its low five bits.
	const bool shift = p_op == TokenKind::ShiftLeft || p_op == TokenKind::ShiftRight || p_op == TokenKind::ShiftRightUnsigned ||
			p_op == TokenKind::ShiftLeftAssign || p_op == TokenKind::ShiftRightAssign || p_op == TokenKind::ShiftRightUnsignedAssign;
	if (p_left == int64_ || (p_right == int64_ && !shift)) {
		// An Int64 keeps its 64 bits through whole-number arithmetic. Division gives a Number, as it
		// always does in AS3, and so does anything with a Number on the other side.
		switch (p_op) {
			case TokenKind::Amp:
			case TokenKind::Pipe:
			case TokenKind::Caret:
			case TokenKind::ShiftLeft:
			case TokenKind::ShiftRight:
			case TokenKind::ShiftRightUnsigned:
			case TokenKind::AmpAssign:
			case TokenKind::PipeAssign:
			case TokenKind::CaretAssign:
			case TokenKind::ShiftLeftAssign:
			case TokenKind::ShiftRightAssign:
			case TokenKind::ShiftRightUnsignedAssign:
				return int64_;
			case TokenKind::Plus:
			case TokenKind::PlusAssign:
			case TokenKind::Minus:
			case TokenKind::MinusAssign:
			case TokenKind::Star:
			case TokenKind::StarAssign:
			case TokenKind::Percent:
			case TokenKind::PercentAssign:
				if (integral(p_left) && integral(p_right)) {
					return int64_;
				}
				break;
			default:
				break;
		}
	}
	return nullptr;
}

// Arithmetic on two of AS3's own primitives.
const Type *Typer::primitive_arithmetic(TokenKind p_op, const Type *p_left, const Type *p_right) {
	switch (p_op) {
		case TokenKind::Plus:
		case TokenKind::PlusAssign:
			if (p_left == string_ || p_right == string_) {
				return string_;
			}
			if (p_left->kind == Type::Any || p_right->kind == Type::Any) {
				return any_; // A string or a number, decided when it runs.
			}
			return p_left == float_ && p_right == float_ ? float_ : number_;
		case TokenKind::Amp:
		case TokenKind::Pipe:
		case TokenKind::Caret:
		case TokenKind::ShiftLeft:
		case TokenKind::ShiftRight:
		case TokenKind::AmpAssign:
		case TokenKind::PipeAssign:
		case TokenKind::CaretAssign:
		case TokenKind::ShiftLeftAssign:
		case TokenKind::ShiftRightAssign:
			return int_;
		case TokenKind::ShiftRightUnsigned:
		case TokenKind::ShiftRightUnsignedAssign:
			return uint_;
		case TokenKind::Minus:
		case TokenKind::MinusAssign:
		case TokenKind::Star:
		case TokenKind::StarAssign:
		case TokenKind::Slash:
		case TokenKind::SlashAssign:
		case TokenKind::Percent:
		case TokenKind::PercentAssign:
			if (p_left->kind == Type::Any || p_right->kind == Type::Any) {
				// A Number, or what Godot's own operator gives for one of Godot's values, decided when it runs.
				return any_;
			}
			return p_left == float_ && p_right == float_ ? float_ : number_;
		default:
			// AS3 computes int + int as a Number; the wrap to 32 bits happens when it is stored in an int.
			return number_;
	}
}

const Type *Typer::arithmetic(TokenKind p_op, const Type *p_left, const Type *p_right) {
	if (p_left->kind == Type::Unknown || p_right->kind == Type::Unknown) {
		return unknown_;
	}
	// An Object may hold anything, as a `*` does: what it holds decides when the line runs.
	p_left = p_left == object_ ? any_ : p_left;
	p_right = p_right == object_ ? any_ : p_right;
	// A string plus anything is a string: the other side is converted.
	if ((p_op == TokenKind::Plus || p_op == TokenKind::PlusAssign) && (p_left == string_ || p_right == string_)) {
		return string_;
	}
	if (const Type *type = object_arithmetic(p_op, p_left, p_right)) {
		return type;
	}
	// On anything but the primitives the result depends on the class. Godot's math types get their
	// rules in a later stage; until then the type is unknown.
	if (!primitive(p_left) || !primitive(p_right)) {
		return unknown_;
	}
	if (const Type *type = int64_arithmetic(p_op, p_left, p_right)) {
		return type;
	}
	return primitive_arithmetic(p_op, p_left, p_right);
}

const Type *Typer::binary(Binary *p_binary) {
	const Type *left = expression(p_binary->left);
	const Type *right = expression(p_binary->right);
	// A whole number written out beside an Int64 is an Int64 too, read digit by digit.
	// Not under `/`: division is done in Numbers.
	if (p_binary->op != TokenKind::Slash && left == int64_ && read_wide_literal(p_binary->right).state == WideLiteral::State::Fits) {
		right = int64_;
	} else if (p_binary->op != TokenKind::Slash && right == int64_ && read_wide_literal(p_binary->left).state == WideLiteral::State::Fits) {
		left = int64_;
	}
	if ((p_binary->op == TokenKind::KwIs || p_binary->op == TokenKind::KwAs) && right->kind == Type::ClassObject && right->element == byte_) {
		error(p_binary->right->offset, "an untyped byte is an int; use 'byte(value)' to convert it");
		return p_binary->op == TokenKind::KwIs ? boolean_ : unknown_;
	}
	if ((p_binary->op == TokenKind::KwIs || p_binary->op == TokenKind::KwAs) && right->kind == Type::ClassObject && right->element == float_) {
		error(p_binary->right->offset, "an untyped float is a Number; use 'is Number' to test it or 'float(value)' to round it");
		return p_binary->op == TokenKind::KwIs ? boolean_ : unknown_;
	}
	switch (p_binary->op) {
		case TokenKind::Less:
		case TokenKind::Greater:
		case TokenKind::LessEqual:
		case TokenKind::GreaterEqual:
			described_binary(p_binary->op, p_binary->left, p_binary->right, p_binary->offset);
			return boolean_;
		case TokenKind::Equal:
		case TokenKind::NotEqual:
		case TokenKind::StrictEqual:
		case TokenKind::StrictNotEqual:
		case TokenKind::KwIs:
		case TokenKind::KwIn:
		case TokenKind::KwInstanceof:
			return boolean_;
		case TokenKind::KwAs:
			if (right->kind == Type::ClassObject) {
				// The type named, as in Adobe's compiler: `x as Number` may be stored in a Number.
				// (When the value is not one, the null it gives becomes 0 on being stored.)
				return right->element;
			}
			return right->kind == Type::Unknown ? unknown_ : any_;
		case TokenKind::AmpAmp:
		case TokenKind::PipePipe:
			return join(left, right);
		case TokenKind::Comma:
			return right;
		default:
			// A string plus anything is a string, whatever the other side is.
			if (!(p_binary->op == TokenKind::Plus && (left == string_ || right == string_))) {
				if (const Type *result = described_binary(p_binary->op, p_binary->left, p_binary->right,
							p_binary->offset)) {
					return result;
				}
			}
			return arithmetic(p_binary->op, left, right);
	}
}

} // namespace kas3
