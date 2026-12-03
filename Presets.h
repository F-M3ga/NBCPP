#pragma once

#include "Types.h"

namespace NBCPP
{
	struct Preset
	{
		std::string name;
		std::string region;
		std::string description;
		std::string tags;          // free text, comma separated
		EntryMap cbpc;             // [CBPC]      selector/alias.param = value
		SimpleParams simple;       // [Simple]    sliders on top of [CBPC]
		SmpParams smp;             // [SMP]       multipliers
		EntryMap smpBones;         // [SMP]       per bone: Gen01.mass = x1.2

		SmpTuning Smp() const { return { smp, smpBones }; }
		EntryMap collision;        // [Collision] selector/node.radius = x1.2
		bool builtin{ false };     // shipped in NBCPP/Presets
		bool user{ false };        // saved in NBCPP/UserPresets (overrides a shipped one with the same name)
	};

	// Text format (also reads NBPP v2 presets).
	bool ParsePreset(const std::string& a_text, const std::string& a_fileName, const std::string& a_folderRegion, Preset& a_out, std::vector<std::string>& a_errors);
	std::string WritePreset(const Preset& a_preset, std::string_view a_marker);

	class PresetLibrary
	{
	public:
		static PresetLibrary& Get();

		void Load();

		// region -> name -> preset
		std::map<std::string, std::map<std::string, Preset>> presets;
		std::map<std::string, std::map<std::string, Preset>> shipped;  // originals (for "reset to shipped")
		int loadedFiles{ 0 };

		const Preset* Find(const std::string& a_region, const std::string& a_name) const;
		std::vector<std::string> Names(const std::string& a_region) const;
		int Count() const;

		bool SaveUser(const Preset& a_preset, std::string& a_msg);
		bool DeleteUser(const std::string& a_region, const std::string& a_name, std::string& a_msg);

	private:
		void LoadDir(const std::filesystem::path& a_dir, bool a_user);
	};

	std::filesystem::path UserPresetPath(const std::string& a_region, const std::string& a_name);
}
