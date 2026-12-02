#pragma once

// Tiny JSON reader/writer (no external dependency). Keeps object key order.

namespace NBCPP::Json
{
	struct Value
	{
		enum class Type : std::uint8_t { Null, Bool, Number, String, Array, Object };

		Type type{ Type::Null };
		bool b{ false };
		double n{ 0.0 };
		std::string s;
		std::vector<Value> items;        // array items or object values
		std::vector<std::string> keys;   // object keys (same index as items)

		static Value MakeObject() { Value v; v.type = Type::Object; return v; }
		static Value MakeArray() { Value v; v.type = Type::Array; return v; }
		static Value Str(std::string a) { Value v; v.type = Type::String; v.s = std::move(a); return v; }
		static Value Num(double a) { Value v; v.type = Type::Number; v.n = a; return v; }
		static Value Bool(bool a) { Value v; v.type = Type::Bool; v.b = a; return v; }

		bool IsObject() const { return type == Type::Object; }
		bool IsArray() const { return type == Type::Array; }
		bool IsString() const { return type == Type::String; }
		bool IsNumber() const { return type == Type::Number; }
		bool IsBool() const { return type == Type::Bool; }
		bool IsNull() const { return type == Type::Null; }

		const Value* Get(std::string_view key) const;
		Value& Set(const std::string& key, Value v);   // replaces or appends
		Value& Push(Value v);

		std::string AsString(const std::string& def = {}) const { return IsString() ? s : def; }
		double AsNumber(double def = 0.0) const { return IsNumber() ? n : def; }
		bool AsBool(bool def = false) const { return IsBool() ? b : def; }

		// convenience lookups with defaults
		std::string GetString(std::string_view key, const std::string& def = {}) const;
		double GetNumber(std::string_view key, double def) const;
		bool GetBool(std::string_view key, bool def) const;
		std::vector<std::string> GetStringList(std::string_view key) const;  // string or array of strings
	};

	bool Parse(const std::string& a_text, Value& a_out, std::string& a_err);
	std::string Write(const Value& a_value, int a_indent = 2);
}
