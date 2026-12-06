#pragma once

#include "Types.h"

// Quick distribute (Simple): give physics to whole groups of characters at once - all named NPCs, your followers,
// all women, a race ... For every region a LOW END and a HIGH END preset; each character gets a blend:
//   Weight mode - CBPC's own weight interpolation (weight 0 = low preset, weight 100 = high preset). No measuring.
//   Body mode   - the measured body (shape measuring): small body = low preset, large body = high preset, in steps.
// Nothing changes in the game until you press "Distribute now" (or the hotkey, or the optional interval).
// The bodies themselves come from your body mod (OBody, BodySlide, ...): NBCPP only gives physics.

namespace NBCPP::Distribute
{
	enum Who : int { kEveryone = 0, kFemales, kMales, kNamed, kFollowers, kPlayer, kRace, kCustom, kWhoCount };
	const char* WhoName(int a_who);

	enum Blend : int { kWeight = 0, kBody = 1 };

	struct RegionPair
	{
		std::string low, high;  // preset names in that region ("" = not used)
	};

	struct Group
	{
		std::string name;
		bool enabled{ true };
		int priority{ 0 };         // 0..39, higher wins when a character is in several groups
		int who{ kFemales };
		bool includePlayer{ false };  // groups other than "Player" skip the player unless this is on
		// extra filters (all optional, combine with AND)
		std::string sex;           // "", "female", "male"
		std::vector<std::string> races, factions, keywords;
		int futa{ 0 };             // 1.5: 0 any, 1 futa only, 2 no futa
		int blend{ kWeight };
		int steps{ 5 };            // body mode: 2..20 levels between low and high
		std::map<std::string, RegionPair> regions;  // region -> low / high

		std::string Conditions() const;  // CBPC condition string ("" = cannot match)
		bool HasPresets() const;
	};

	struct Settings
	{
		bool enabled{ true };
		bool overRules{ true };        // Quick distribute wins over Rules (NPC assignments always win)
		std::uint32_t hotkey{ 0 };     // DirectX scan code, 0 = none
		bool intervalOn{ false };      // re-distribute every X seconds (off: only the button / hotkey)
		float intervalSeconds{ 120.0f };
		float measureWait{ 3.0f };     // body mode: seconds between measuring and writing
		bool onlyNearby{ true };       // body mode: measure loaded characters only (others get the weight blend until measured)
		std::vector<Group> groups;
	};

	// The settings you edit (saved to NBCPP/Distribute.ini) ...
	Settings Get();
	void Set(const Settings& a_settings);
	std::uint32_t Hotkey();  // thread safe, cheap (input thread)
	// ... and the set that is really in the game (saved to NBCPP/DistributeActive.ini when you distribute).
	Settings Active();
	bool PendingChanges();  // edited settings differ from the active set

	void Init();          // data loaded
	void OnGameLoaded();  // body steps of runtime characters are forgotten

	// Main thread. Makes the edited settings active, measures (body mode), writes the CBPC files (one reload) and updates SMP.
	std::string DistributeNow(const std::string& a_reason = "button");
	// Turns Quick distribute off in the game (files removed, one reload). Your groups stay saved.
	std::string Clear();
	// Dashboard switch: on / off for the edited AND the active set (applies at once).
	void SetEnabled(bool a_on);

	struct Preview
	{
		int loaded{ 0 };   // loaded characters checked
		int get{ 0 };      // get something from Quick distribute
		int change{ 0 };   // would change compared with now
		std::map<std::string, int> perGroup;  // group name -> characters it wins
		std::vector<std::string> examples;    // "Aela: Breasts Low~High (Followers)"
	};
	Preview MakePreview();  // main thread, uses the edited settings

	// ---- used by Apply / SMP / Inspect / Notify ----
	struct BodyStep
	{
		int step{ 0 }, steps{ 1 };
		float T() const { return steps > 1 ? static_cast<float>(step) / static_cast<float>(steps - 1) : 0.5f; }
	};
	// body-mode results of the last distribution: key -> group name -> region -> step
	std::map<std::string, std::map<std::string, std::map<std::string, BodyStep>>> BodySteps();

	// Main thread. The group that gives a_region to a_actor (active set), nullptr if none.
	const Group* WinnerFor(const Settings& a_set, RE::Actor* a_actor, const std::string& a_region);

	struct Effective
	{
		std::string preset;   // "Firm_Big" or "Soft_Low ~ Firm_Big 63%"
		std::string source;   // "NPC assignment", "rule 'x'", "Quick distribute 'Women'"
	};
	// Main thread. What every region of a_actor uses, in NBCPP's order: NPC assignment > (Quick distribute <> rules) > nothing.
	std::map<std::string, Effective> EffectiveFor(RE::Actor* a_actor);

	// SMP: replaces / adds the tuning of regions a Quick distribute group decides (store lock held by the caller).
	void AdjustSmp(RE::Actor* a_actor, const std::map<std::string, std::string>& a_sources, std::map<std::string, SmpTuning>& a_params);

	struct Stats
	{
		std::string lastRun;      // "12:03:11 button: 34 characters, 5 changed"
		int runs{ 0 };
		int bodyMeasured{ 0 };
	};
	Stats GetStats();
	std::string Status();

	// pure helpers (unit tested)
	Value BlendWeight(const std::optional<Value>& a_low, const std::optional<Value>& a_high, std::optional<Value> a_base);
	Value BlendBody(const std::optional<Value>& a_low, const std::optional<Value>& a_high, std::optional<Value> a_base, float a_t);
	int StepFor(float a_t, int a_steps);
	std::string ToIni(const Settings& a_s);
	Settings FromIniText(const std::string& a_text);
}
