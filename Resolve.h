#pragma once

#include "Types.h"

// Pure preset maths: value modes, selectors, simple mode, mirroring. No game dependency.

namespace NBCPP::Resolve
{
	// "0.5" | "+=0.2" | "-=0.2" | "x1.5"   (one token)
	bool ParseNum(const std::string& a_token, Num& a_out);
	std::string FormatNum(const Num& a_num);
	// "x1.5" or "0.5 0.4" or "x1.5 x1.2"
	bool ParseEntry(const std::string& a_text, Entry& a_out);
	std::string FormatEntry(const Entry& a_entry);

	// Applies a value to the base. Returns false when a base is needed but missing.
	bool Apply(const Num& a_num, std::optional<float> a_base, float& a_out);

	// ---- selectors ----
	// "*" all aliases of the region, "*L"/"*R" one side, "*1".."*9" chain bone, "*0" bones without a number, "*1L" both.
	bool IsSelector(const std::string& a_key);
	bool MatchSelector(const std::string& a_selector, const std::string& a_alias);
	int Specificity(const std::string& a_key);  // higher wins
	char SideOf(const std::string& a_name);      // 'L', 'R' or 0
	int ChainIndex(const std::string& a_name);   // first digit, 0 when none

	// Default CBPC value when the user's configs do not set a parameter (only where it is known).
	std::optional<float> KnownDefault(const std::string& a_param);

	using BaseLookup = std::function<std::optional<Value>(const std::string& alias, const std::string& param)>;
	using BaseParams = std::function<std::vector<std::string>(const std::string& alias)>;

	struct Result
	{
		AliasMap values;
		std::vector<std::string> skipped;  // "alias.param" that needed a base value but had none
	};

	// Turns preset entries + simple sliders into concrete CBPC values for the given region aliases.
	Result ResolveCbpc(const EntryMap& a_entries, const SimpleParams& a_simple,
		const std::vector<std::string>& a_regionAliases, const BaseLookup& a_base, const BaseParams& a_baseParams);

	// Collision radius factor for a node from [Collision] entries (selectors work on node names too).
	float CollisionRadiusFactor(const EntryMap& a_collision, const std::string& a_node);

	// Copies one side to the other (R -> L or L -> R), mirroring side-dependent parameters.
	// Returns how many entries were written.
	int Mirror(EntryMap& a_entries, char a_fromSide);

	std::string OtherSideName(const std::string& a_name);  // empty when it has no side
}
