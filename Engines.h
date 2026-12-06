#pragma once

// 1.5: which physics engine moves a body region, and futa detection.
//
// Engine (per character, per region): Auto = leave it as your body / xml set it up; CBPC only = SMP bones of that
// region switched off; SMP only = CBPC nodes of that region stopped; Off = both off. Runtime only (CBPC
// StopPhysics/StartPhysics + FSMP TogglePhysics), re-done when the character loads, after an SMP file swap and after
// distance culling. NBCPP never edits a body or xml: "SMP only" needs SMP bones for that region in the worn xml.
// The schlong (Genitals) is left to Schlong Physics Swapper when it is installed.
//
// Futa: a female character with schlong bones (NPC Genitals01) in her skeleton. Detected when characters load;
// rules and Quick distribute groups can filter "futa only" / "no futa" (written as an actor list in the CBPC files).

namespace NBCPP::Futa
{
	void Init();          // data loaded: Futa.ini + load event
	void OnGameLoaded();  // runtime (FF) characters are forgotten

	bool IsFuta(const std::string& a_key);
	bool IsFuta(RE::Actor* a_actor);  // main thread: checks the skeleton now (and remembers the result)
	std::vector<std::string> Keys();  // sorted
	int Count();

	// Condition parts (pure on the current list). Only: "ActorFormId(a) OR ActorFormId(b)" (never-condition when the
	// list is empty). Exclude: "NOT ActorFormId(a) AND NOT ActorFormId(b)" ("" when the list is empty).
	std::string OnlyCondition();
	std::string ExcludeCondition();

	// Rules / groups that use the filter tell NBCPP to re-apply when the list changes.
	void SetUsed(bool a_used);

	// pure helpers (unit tested)
	std::string OnlyConditionFor(const std::vector<std::string>& a_keys);
	std::string ExcludeConditionFor(const std::vector<std::string>& a_keys);
}

namespace NBCPP::Engine
{
	enum Mode : int { kAuto = 0, kCbpcOnly, kSmpOnly, kOff, kModeCount };
	const char* ModeName(int a_mode);
	const char* ModeHelp(int a_mode);

	void Init();  // data loaded: EngineOverrides.ini + load event
	void OnGameLoaded();

	int Get(const std::string& a_key, const std::string& a_region);
	// Saves and applies at once (main thread job). Returns a short message.
	std::string Set(const std::string& a_key, const std::string& a_region, int a_mode);
	std::map<std::string, int> For(const std::string& a_key);  // regions that are not Auto
	int Count();  // characters with an override

	// "" = can be overridden, else the reason (shown in the menu)
	std::string Blocked(const std::string& a_region);

	// After something rebuilt the physics of a character (SMP swap, culling restore): do the overrides again.
	void Reapply(RE::FormID a_id, float a_delay = 1.0f);
	void ReapplyAll();  // NBCPP switched on / off

	// pure helpers (unit tested)
	std::string ToIni(const std::map<std::string, std::map<std::string, int>>& a_map);
	std::map<std::string, std::map<std::string, int>> FromIniText(const std::string& a_text);
}
