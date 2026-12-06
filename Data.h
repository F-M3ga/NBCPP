#pragma once

#include "Json.h"
#include "Presets.h"

namespace NBCPP
{
	struct ManagedNpc
	{
		std::string name;
		std::map<std::string, std::string> regions;  // region -> preset
		std::map<std::string, Tweak> tweaks;         // region -> per NPC sliders on top of the preset
		std::map<std::string, std::string> smpPresets;  // region -> separate preset whose [SMP] part is used (1.5)
		Json::Value raw;                             // original json (unknown fields are kept when saving)
		bool IsEmpty() const { return regions.empty() && smpPresets.empty(); }
	};

	struct BodyMorphCond
	{
		std::string morph;       // e.g. "Breasts"
		float min{ -1000.0f };
		float max{ 1000.0f };
	};

	// Condition of a rule that can never match (a list had only unreadable entries).
	inline constexpr auto kNeverCondition = "IsFemale() AND IsMale()"sv;

	struct Rule
	{
		std::string source;      // "UserRules.json" or a pack file name
		std::string name;
		bool enabled{ true };
		int priority{ 0 };       // 0..39, higher wins
		std::string sex;         // "", "female", "male"
		std::vector<std::string> races, factions, keywords, npcs, actorBases;
		std::optional<bool> player, follower, unique;
		int futa{ 0 };           // 1.5: 0 any, 1 futa only (female with schlong bones), 2 no futa
		std::optional<float> weightMin, weightMax;  // runtime
		std::optional<BodyMorphCond> bodyMorph;     // runtime
		std::map<std::string, std::string> presets; // region -> preset
		Json::Value raw;                            // original json (unknown fields are kept when saving)

		std::string Id() const { return source + ":" + name; }
		bool IsRuntime() const { return weightMin || weightMax || bodyMorph; }
		std::string NativeConditions() const;  // CBPC condition string (without runtime parts)
	};

	class Store
	{
	public:
		static Store& Get();

		std::recursive_mutex lock;  // shared by UI, game thread and callbacks

		std::map<std::string, ManagedNpc> npcs;  // key -> npc
		std::vector<Rule> rules;                 // packs + user rules (user rules last)
		std::set<std::string> disabledPackRules; // Rule::Id() of pack rules the user switched off
		std::set<std::string> enabledPackRules;  // Rule::Id() of pack rules (shipped off) the user switched on

		bool RuleOn(const Rule& a_rule) const;   // enabled, including the user's on/off choice for pack rules
		void SetRuleOn(Rule& a_rule, bool a_on);

		bool dirty{ false };
		bool managedBroken{ false };  // ManagedNPCs.json could not be read -> never overwritten
		bool userRulesBroken{ false };
		bool loaded{ false };
		std::string lastStatus;

		void LoadAll();  // config, presets, CBPC scan, npcs, rules, migration
		void LoadManaged();
		bool SaveManaged(std::string& a_msg);
		void LoadRules();
		bool SaveUserRules(std::string& a_msg);

		void Assign(const std::string& a_key, const std::string& a_name, const std::string& a_region, const std::string& a_preset);
		void SetTweak(const std::string& a_key, const std::string& a_region, const Tweak& a_tweak);
		// "" = none: the SMP part of the normal preset counts again
		void AssignSmp(const std::string& a_key, const std::string& a_name, const std::string& a_region, const std::string& a_preset);
		void Unmanage(const std::string& a_key);

		static std::string ConditionFor(const std::string& a_key);
		static bool IsRuntimeKey(const std::string& a_key);
	};

	// Region -> preset for an actor (managed NPC first, then the best matching rule). Main thread.
	std::map<std::string, std::string> EffectivePresets(RE::Actor* a_actor, std::map<std::string, std::string>* a_sources = nullptr);

	// Results of runtime rule checks (weight / body morph), filled by Apply.cpp. Thread safe.
	namespace RuntimeCache
	{
		bool Matches(const std::string& a_ruleId, RE::FormID a_actor);
		bool Set(const std::string& a_ruleId, RE::FormID a_actor, bool a_match);  // true when it changed
		std::vector<RE::FormID> Members(const std::string& a_ruleId);
		void Clear();
	}

	// Imports NBPP v2 data once (NBPP files are only read).
	void MigrateFromNbpp();
}
