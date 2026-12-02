#pragma once

// CBPC condition strings, parsed exactly like CBPC 1.8.0 does (AND first, then OR, "NOT " prefix).

namespace NBCPP
{
	struct CondItem
	{
		bool negate{ false };
		std::string type;  // "IsFemale", "ActorFormId", ...
		std::string arg;   // text inside the brackets
	};

	struct Conditions
	{
		std::string text;
		std::vector<std::vector<CondItem>> andGroups;  // AND of (OR groups)

		bool Empty() const { return andGroups.empty(); }
		std::size_t AndCount() const { return andGroups.size(); }
	};

	Conditions ParseConditions(const std::string& a_text);

	// Joins two condition strings with AND (both are AND-of-OR, so this stays correct for CBPC).
	std::string AndConditions(const std::string& a, const std::string& b);

	// Characters that must not appear inside a CBPC condition argument.
	bool SafeConditionArg(std::string_view s);

	enum class Tri : std::uint8_t { False, True, Unknown };
}
