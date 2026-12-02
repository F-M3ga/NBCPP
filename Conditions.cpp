#include "Conditions.h"
#include "Util.h"

namespace NBCPP
{
	namespace
	{
		// Same algorithm as CBPC's SplitConditions: split on the delimiter only outside brackets.
		std::vector<std::string> Split(const std::string& str, const std::string& delimiter)
		{
			std::vector<std::string> result;
			std::size_t start = 0;
			int depth = 0;
			for (std::size_t i = 0; i < str.size(); i++) {
				char c = str[i];
				if (c == '(' || c == '[' || c == '{') {
					depth++;
				} else if (c == ')' || c == ']' || c == '}') {
					depth--;
				} else if (depth == 0 && str.compare(i, delimiter.size(), delimiter) == 0) {
					result.push_back(Util::Trim(str.substr(start, i - start)));
					i += delimiter.size() - 1;
					start = i + 1;
				}
			}
			result.push_back(Util::Trim(str.substr(start)));
			return result;
		}

		CondItem ParseItem(std::string s)
		{
			CondItem item;
			s = Util::Trim(s);
			if (Util::IStartsWith(s, "not ")) {
				item.negate = true;
				s = Util::Trim(s.substr(4));
			}
			// CBPC: splitMulti(line, "()[]{}") -> [0] type, [1] argument
			std::size_t open = s.find_first_of("([{");
			if (open == std::string::npos) {
				item.type = Util::Trim(s);
				return item;
			}
			item.type = Util::Trim(s.substr(0, open));
			std::size_t close = s.find_first_of(")]}", open + 1);
			item.arg = Util::Trim(s.substr(open + 1, close == std::string::npos ? std::string::npos : close - open - 1));
			return item;
		}
	}

	Conditions ParseConditions(const std::string& a_text)
	{
		Conditions c;
		c.text = Util::Trim(a_text);
		if (c.text.empty()) {
			return c;
		}
		for (auto& andPart : Split(c.text, "AND")) {
			std::vector<CondItem> group;
			for (auto& orPart : Split(andPart, "OR")) {
				if (!orPart.empty()) {
					group.push_back(ParseItem(orPart));
				}
			}
			if (!group.empty()) {
				c.andGroups.push_back(std::move(group));
			}
		}
		return c;
	}

	std::string AndConditions(const std::string& a, const std::string& b)
	{
		auto ta = Util::Trim(a);
		auto tb = Util::Trim(b);
		if (ta.empty()) {
			return tb;
		}
		if (tb.empty()) {
			return ta;
		}
		return ta + " AND " + tb;
	}

	bool SafeConditionArg(std::string_view s)
	{
		if (s.empty()) {
			return false;
		}
		// brackets end the argument, '#' starts a comment, '=' confuses the key/value split
		return s.find_first_of("()[]{}#=\r\n") == std::string_view::npos;
	}
}
