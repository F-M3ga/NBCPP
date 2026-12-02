#include "Json.h"

namespace NBCPP::Json
{
	const Value* Value::Get(std::string_view key) const
	{
		if (!IsObject()) {
			return nullptr;
		}
		for (std::size_t i = 0; i < keys.size(); ++i) {
			if (keys[i] == key) {
				return &items[i];
			}
		}
		return nullptr;
	}

	Value& Value::Set(const std::string& key, Value v)
	{
		if (!IsObject()) {
			*this = MakeObject();
		}
		for (std::size_t i = 0; i < keys.size(); ++i) {
			if (keys[i] == key) {
				items[i] = std::move(v);
				return items[i];
			}
		}
		keys.push_back(key);
		items.push_back(std::move(v));
		return items.back();
	}

	Value& Value::Push(Value v)
	{
		if (!IsArray()) {
			*this = MakeArray();
		}
		items.push_back(std::move(v));
		return items.back();
	}

	std::string Value::GetString(std::string_view key, const std::string& def) const
	{
		auto v = Get(key);
		return v ? v->AsString(def) : def;
	}

	double Value::GetNumber(std::string_view key, double def) const
	{
		auto v = Get(key);
		return v ? v->AsNumber(def) : def;
	}

	bool Value::GetBool(std::string_view key, bool def) const
	{
		auto v = Get(key);
		return v ? v->AsBool(def) : def;
	}

	std::vector<std::string> Value::GetStringList(std::string_view key) const
	{
		std::vector<std::string> out;
		auto v = Get(key);
		if (!v) {
			return out;
		}
		if (v->IsString()) {
			if (!v->s.empty()) {
				out.push_back(v->s);
			}
		} else if (v->IsArray()) {
			for (auto& i : v->items) {
				if (i.IsString() && !i.s.empty()) {
					out.push_back(i.s);
				}
			}
		}
		return out;
	}

	namespace
	{
		struct Parser
		{
			const std::string& t;
			std::size_t p{ 0 };
			std::string err;
			int depth{ 0 };

			void Ws()
			{
				while (p < t.size()) {
					char c = t[p];
					if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
						++p;
					} else if (c == '/' && p + 1 < t.size() && t[p + 1] == '/') {  // allow // comments
						while (p < t.size() && t[p] != '\n') {
							++p;
						}
					} else {
						break;
					}
				}
			}

			bool Fail(const std::string& why)
			{
				if (err.empty()) {
					// line number for the user
					int line = 1;
					for (std::size_t i = 0; i < p && i < t.size(); ++i) {
						if (t[i] == '\n') {
							++line;
						}
					}
					err = std::format("{} (line {})", why, line);
				}
				return false;
			}

			static void AppendUtf8(std::string& out, std::uint32_t cp)
			{
				if (cp < 0x80) {
					out.push_back(static_cast<char>(cp));
				} else if (cp < 0x800) {
					out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
					out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
				} else if (cp < 0x10000) {
					out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
					out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
					out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
				} else {
					out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
					out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
					out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
					out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
				}
			}

			bool String(std::string& out)
			{
				if (p >= t.size() || t[p] != '"') {
					return Fail("expected '\"'");
				}
				++p;
				while (p < t.size()) {
					char c = t[p++];
					if (c == '"') {
						return true;
					}
					if (c == '\\') {
						if (p >= t.size()) {
							break;
						}
						char e = t[p++];
						switch (e) {
						case '"': out.push_back('"'); break;
						case '\\': out.push_back('\\'); break;
						case '/': out.push_back('/'); break;
						case 'b': out.push_back('\b'); break;
						case 'f': out.push_back('\f'); break;
						case 'n': out.push_back('\n'); break;
						case 'r': out.push_back('\r'); break;
						case 't': out.push_back('\t'); break;
						case 'u': {
							if (p + 4 > t.size()) {
								return Fail("bad \\u escape");
							}
							std::uint32_t cp = 0;
							auto [ptr, ec] = std::from_chars(t.data() + p, t.data() + p + 4, cp, 16);
							if (ec != std::errc{} || ptr != t.data() + p + 4) {
								return Fail("bad \\u escape");
							}
							p += 4;
							AppendUtf8(out, cp);
							break;
						}
						default:
							return Fail("bad escape");
						}
					} else {
						out.push_back(c);
					}
				}
				return Fail("unterminated string");
			}

			bool Number(Value& out)
			{
				std::size_t start = p;
				if (p < t.size() && (t[p] == '-' || t[p] == '+')) {
					++p;
				}
				while (p < t.size() && (std::isdigit(static_cast<unsigned char>(t[p])) || t[p] == '.' || t[p] == 'e' || t[p] == 'E' || t[p] == '-' || t[p] == '+')) {
					++p;
				}
				std::string num = t.substr(start, p - start);
				if (!num.empty() && num[0] == '+') {
					num.erase(0, 1);
				}
				double v{};
				auto [ptr, ec] = std::from_chars(num.data(), num.data() + num.size(), v);
				if (ec != std::errc{} || ptr != num.data() + num.size() || num.empty()) {
					return Fail("bad number '" + num + "'");
				}
				out = Value::Num(v);
				return true;
			}

			bool Literal(const char* word, std::size_t len)
			{
				if (t.compare(p, len, word) == 0) {
					p += len;
					return true;
				}
				return false;
			}

			bool Val(Value& out)
			{
				if (++depth > 64) {
					return Fail("nested too deep");
				}
				Ws();
				if (p >= t.size()) {
					return Fail("unexpected end");
				}
				char c = t[p];
				bool ok = false;
				if (c == '{') {
					++p;
					out = Value::MakeObject();
					Ws();
					if (p < t.size() && t[p] == '}') {
						++p;
						ok = true;
					} else {
						while (true) {
							Ws();
							std::string key;
							if (!String(key)) {
								return false;
							}
							Ws();
							if (p >= t.size() || t[p] != ':') {
								return Fail("expected ':'");
							}
							++p;
							Value v;
							if (!Val(v)) {
								return false;
							}
							out.Set(key, std::move(v));
							Ws();
							if (p < t.size() && t[p] == ',') {
								++p;
								Ws();
								if (p < t.size() && t[p] == '}') {  // tolerate trailing comma
									++p;
									ok = true;
									break;
								}
								continue;
							}
							if (p < t.size() && t[p] == '}') {
								++p;
								ok = true;
								break;
							}
							return Fail("expected ',' or '}'");
						}
					}
				} else if (c == '[') {
					++p;
					out = Value::MakeArray();
					Ws();
					if (p < t.size() && t[p] == ']') {
						++p;
						ok = true;
					} else {
						while (true) {
							Value v;
							if (!Val(v)) {
								return false;
							}
							out.items.push_back(std::move(v));
							Ws();
							if (p < t.size() && t[p] == ',') {
								++p;
								Ws();
								if (p < t.size() && t[p] == ']') {
									++p;
									ok = true;
									break;
								}
								continue;
							}
							if (p < t.size() && t[p] == ']') {
								++p;
								ok = true;
								break;
							}
							return Fail("expected ',' or ']'");
						}
					}
				} else if (c == '"') {
					std::string s;
					ok = String(s);
					out = Value::Str(std::move(s));
				} else if (Literal("true", 4)) {
					out = Value::Bool(true);
					ok = true;
				} else if (Literal("false", 5)) {
					out = Value::Bool(false);
					ok = true;
				} else if (Literal("null", 4)) {
					out = Value{};
					ok = true;
				} else {
					ok = Number(out);
				}
				--depth;
				return ok;
			}
		};

		void Escape(std::string& out, const std::string& s)
		{
			out.push_back('"');
			for (unsigned char c : s) {
				switch (c) {
				case '"': out += "\\\""; break;
				case '\\': out += "\\\\"; break;
				case '\n': out += "\\n"; break;
				case '\r': out += "\\r"; break;
				case '\t': out += "\\t"; break;
				default:
					if (c < 0x20) {
						out += std::format("\\u{:04x}", static_cast<unsigned>(c));
					} else {
						out.push_back(static_cast<char>(c));
					}
				}
			}
			out.push_back('"');
		}

		void WriteImpl(std::string& out, const Value& v, int indent, int level)
		{
			auto nl = [&](int lvl) {
				if (indent > 0) {
					out.push_back('\n');
					out.append(static_cast<std::size_t>(lvl * indent), ' ');
				}
			};
			switch (v.type) {
			case Value::Type::Null: out += "null"; break;
			case Value::Type::Bool: out += v.b ? "true" : "false"; break;
			case Value::Type::Number:
				{
					if (std::isfinite(v.n) && v.n == std::floor(v.n) && std::fabs(v.n) < 1e15) {
						out += std::format("{}", static_cast<long long>(v.n));
					} else {
						out += std::format("{}", std::isfinite(v.n) ? v.n : 0.0);
					}
					break;
				}
			case Value::Type::String: Escape(out, v.s); break;
			case Value::Type::Array:
				{
					if (v.items.empty()) {
						out += "[]";
						break;
					}
					// short arrays of scalars on one line
					bool simple = v.items.size() <= 8 && std::all_of(v.items.begin(), v.items.end(), [](const Value& i) { return !i.IsArray() && !i.IsObject(); });
					out.push_back('[');
					for (std::size_t i = 0; i < v.items.size(); ++i) {
						if (i) {
							out.push_back(',');
							if (simple) {
								out.push_back(' ');
							}
						}
						if (!simple) {
							nl(level + 1);
						}
						WriteImpl(out, v.items[i], indent, level + 1);
					}
					if (!simple) {
						nl(level);
					}
					out.push_back(']');
					break;
				}
			case Value::Type::Object:
				{
					if (v.items.empty()) {
						out += "{}";
						break;
					}
					out.push_back('{');
					for (std::size_t i = 0; i < v.items.size(); ++i) {
						if (i) {
							out.push_back(',');
						}
						nl(level + 1);
						Escape(out, v.keys[i]);
						out += indent > 0 ? ": " : ":";
						WriteImpl(out, v.items[i], indent, level + 1);
					}
					nl(level);
					out.push_back('}');
					break;
				}
			}
		}
	}

	bool Parse(const std::string& a_text, Value& a_out, std::string& a_err)
	{
		std::string text = a_text;
		if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) {
			text.erase(0, 3);
		}
		Parser parser{ text, 0, {}, 0 };
		Value v;
		if (!parser.Val(v)) {
			a_err = parser.err.empty() ? "invalid json" : parser.err;
			return false;
		}
		parser.Ws();
		if (parser.p != text.size()) {
			parser.Fail("unexpected text after the end");
			a_err = parser.err;
			return false;
		}
		a_out = std::move(v);
		return true;
	}

	std::string Write(const Value& a_value, int a_indent)
	{
		std::string out;
		WriteImpl(out, a_value, a_indent, 0);
		out.push_back('\n');
		return out;
	}
}
