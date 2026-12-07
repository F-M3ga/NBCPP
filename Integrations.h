#pragma once

#include "Diag.h"

// Optional integrations. Each one checks itself and stays off (with a clear note) when its mod is missing:
//  GT      - GT Softbody: presets per character, GT Ultra on/off, conflict checks, physics reset
//  Scenes  - OStim: during scenes keep CBPC (optional scene presets), switch 3BA to SMP, or do nothing
// Settings: Data/SKSE/Plugins/NBCPP/Integrations.ini (user file, survives updates).

namespace NBCPP::GT
{
	inline constexpr const char* kPlugin = "HDT SMP Object - Simple.esp";
	// Is this plugin active in the load order? (several ways: normal, light, and the raw file list)
	bool PluginActive(std::string_view a_name, std::string* a_how = nullptr);
	inline constexpr const char* kFolder = "meshes\\actors\\character\\character assets\\";

	struct Settings
	{
		bool enabled{ true };                         // master switch for every GT tool (presets, Ultra, hotkeys)
		bool applyPresets{ true };
		std::map<std::string, std::string> presets;  // "player" / NPC key / "race:<EditorID>" -> GT xml file name
		std::uint32_t ultraPlayerKey{ 0 };            // DirectX scan codes, 0 = unbound
		std::uint32_t ultraTargetKey{ 0 };
		std::uint32_t resetKey{ 0 };
		std::set<std::string> ultra;                  // "player" or "Plugin.esp|0x123" (unique NPC bases)
	};
	Settings Get();
	void Set(const Settings& a_settings);

	bool Installed();                      // GT plugin active
	bool IsGTBody(RE::Actor* a_actor);     // 3D has GT's "Softbody" or Ultra's "GTC" node
	bool IsUltraBody(RE::Actor* a_actor);  // "GTC" node
	std::vector<std::string> PresetFiles();  // softbody*.xml in GT's folder (loose files)
	std::string PresetFor(RE::Actor* a_actor, std::string* a_source = nullptr);
	void ApplyPreset(RE::Actor* a_actor);  // main thread, async
	std::string ApplyPresetsNearby();

	// GT Ultra (body swap for female characters: player or unique NPCs)
	std::string UltraProblem();            // empty = can be used
	bool UltraOn(RE::Actor* a_actor);
	std::string SetUltra(RE::Actor* a_actor, bool a_on, bool a_remember = true);
	std::string ToggleUltra(RE::Actor* a_actor);

	std::string ResetPhysics(RE::Actor* a_actor);  // reloads every SMP file on the character (fresh simulation)
	RE::Actor* TargetActor();                      // console selection, else the character right in front of you

	int WeightModeState();  // -1 unknown, 0 off, 1 on (GT's own weight based preset choice)
	std::vector<Diag::Finding> Checks();
	std::string LastStatus();

	void Init();
	void OnGameLoaded();
}

namespace NBCPP::Scenes
{
	enum class Mode : int { KeepCbpc = 0, SwitchToSmp = 1, Nothing = 2 };
	struct Settings
	{
		bool enabled{ false };
		Mode mode{ Mode::KeepCbpc };
		bool playerScenesOnly{ false };
		bool ultra{ false };                                  // GT Ultra body during scenes (leave off if GT's own OStim option does it)
		std::map<std::string, std::string> presets;           // region -> preset used during scenes (KeepCbpc mode)
	};
	Settings Get();
	void Set(const Settings& a_settings);
	void EndAll();  // undo everything NBCPP changed for characters in scenes
	int EventsSeen(std::string* a_last = nullptr);  // OStim mod events received this session
	std::string TestSmpSwitch(RE::Actor* a_actor, float a_seconds);  // self-test: 3BA toggle spell, back after a_seconds

	bool OStimInstalled();
	bool SmpSwitchAvailable(std::string* a_why = nullptr);  // 3BA toggle spells found
	struct Active
	{
		RE::FormID id{ 0 };
		std::string name;
		bool cbpcScene{ false }, toggledSmp{ false }, ultra{ false };
	};
	std::vector<Active> ActiveActors();
	bool InScene(RE::FormID a_id);  // thread safe: character is in an OStim scene NBCPP tracks
	std::string WriteProfiles();
	std::string LastStatus();

	void Init();
	void OnGameLoaded();
	void Rescan();
}
