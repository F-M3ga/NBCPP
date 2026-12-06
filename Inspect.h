#pragma once

#include "Types.h"

// "Who moves this?" - shows which mod drives each body part of an NPC and lets you switch CBPC / SMP off for a moment.

namespace NBCPP::Inspect
{
	struct ParamSource
	{
		Value value;
		std::string file;  // config file that set it last
	};

	struct AliasInfo
	{
		std::string alias;
		std::vector<std::string> nodes;          // skeleton nodes CBPC moves with this alias
		std::vector<std::string> files;          // config files that change it for this NPC (lowest first)
		std::map<std::string, ParamSource> values;
	};

	struct RegionInfo
	{
		std::string name;
		std::string preset;      // NBCPP preset (empty = none)
		std::string presetFrom;  // "NPC assignment" / "rule 'x'"
		std::vector<AliasInfo> aliases;
		std::vector<std::string> collisionNodes;
		std::vector<std::string> smpBones;       // dynamic SMP bones of this region
		std::vector<std::string> smpFiles;
		std::vector<std::string> notes;          // conflicts, SPS, ...
	};

	struct Report
	{
		bool ready{ false };
		bool smpPending{ false };
		std::string key;
		std::string name;
		std::string collisionFile;
		std::vector<RegionInfo> regions;
		std::vector<std::string> smpFiles;  // "armor addon: file (original)"
		std::vector<std::string> notes;
		std::uint64_t generation{ 0 };
	};

	// Thread safe: builds the report on the main thread (SMP part arrives a moment later).
	void Request(const std::string& a_key);
	Report Get();
	// Which engine moves each region of a character right now: "CBPC" / "SMP" / "CBPC + SMP" / "none".
	// Cached; older than a_maxAgeSeconds = measured again in the background (thread safe, for the NPCs tab).
	std::optional<std::map<std::string, std::string>> EnginesFor(const std::string& a_key, float a_maxAgeSeconds = 10.0f);
	std::string ToText(const Report& a_report);
	bool Save(const Report& a_report, std::string& a_msg);  // NBCPP/Exports/Inspect_<name>.txt

	// Test: switch physics of one region off for a few seconds. a_what: 0 = CBPC, 1 = SMP, 2 = both.
	void TestRegion(const std::string& a_key, const std::string& a_region, int a_what, float a_seconds);
	std::string TestStatus();
}
