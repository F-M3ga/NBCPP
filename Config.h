#pragma once

namespace NBCPP
{
	struct Region
	{
		std::string name;                        // "Breasts"
		std::vector<std::string> cbpcAliases;    // exact CBPC alias names
		std::vector<std::string> cbpcKeywords;   // any alias containing one of these words
		std::vector<std::string> smpKeywords;    // SMP bone names containing one of these words
		std::vector<std::string> collisionNodes; // CBPC collision node names containing one of these words
		std::string cbpcLabel{};                 // editor heading for the CBPC part (e.g. "Hard / erect (CBPC)")
		std::string smpLabel{};                  // editor heading for the SMP part (e.g. "Soft (SMP)")
	};

	// Name shown in the menu ("Genitals" is the schlong; the region name itself stays the same for files and presets)
	inline std::string RegionLabel(const std::string& a_region)
	{
		return a_region == "Genitals" ? std::string("Schlong (Genitals)") : a_region;
	}

	struct Settings
	{
		// [General]
		bool enabled{ true };             // global on/off (Disable NBCPP)
		int priority{ 100 };              // CBPC priority of per-NPC files
		int rulePriority{ 60 };           // CBPC priority base of rule files (+ rule priority 0..39)
		bool debugLog{ false };
		std::uint32_t disableHotkey{ 0 }; // DirectX scan code, 0 = unbound
		// [Live]
		bool autoApply{ false };
		int autoApplyDelayMs{ 750 };
		// [SMP]
		bool smpEnabled{ true };
		bool smpAutoApply{ true };
		float smpApplyDelaySeconds{ 12.0f };
		bool smpSkipGenitalsWithSPS{ true };
		// [Collision]
		bool collisionEnabled{ true };
		int collisionPriority{ 1000 };
		// [Rules]
		bool rulesEnabled{ true };
		bool bodyMorphRules{ true };
		float runtimeRuleDelaySeconds{ 10.0f };
		// [Editor]
		std::vector<std::string> paramList;
		// [Output]  absolute path of an EMPTY mod folder (MO2: mods\NBCPP Output, at the bottom of the left list).
		// The SMP Lab "bakes" files only into this folder, never into Data or another mod.
		std::string outputFolder;
		// [Lab]
		bool labKeepLive{ true };       // re-apply the live SMP Lab tuning after loading a save
		bool labInvertUpDown{ false };  // swap up / down of the SMP Lab sliders (meshes with a flipped X axis)
		bool labWatchdog{ true };       // put the live tuning back when SPS / an equip switches the file back
		// [UI]
		bool showAdvanced{ false };     // menu: show the advanced settings (off = only the basics)
		bool newMenu{ true };           // 1.8: MenuStyle = New (grouped pages) | Classic (the 1.7 tab list)
		bool allShipped{ false };       // 1.8: PresetList = Standard (max 9 per body part) | All (every shipped preset)
		std::uint32_t liveHotkey{ 0 };  // 1.8: opens / closes the live preview panel (DirectX scan code, 0 = none)
		std::uint32_t liveMouseKey{ 56 };  // 1.8: hold for the mouse in the live panel (56 = Left Alt, 0 = always mouse)
		// [Standard] 1.8: region -> the standard presets (max 9; the first 3 are "recommended")
		std::map<std::string, std::vector<std::string>> standard;
		// [Looks] 1.8: one look for everyone (Quick setup). region -> small body preset > large body preset
		struct Look
		{
			std::string name;
			std::vector<std::pair<std::string, std::pair<std::string, std::string>>> parts;  // region -> (small, large)
		};
		std::vector<Look> looks;        // in file order, the first 3 are "recommended"
		// [OtherPhysicsMods] 1.8
		bool yieldOn{ true };           // step aside for body parts other physics mods take over (Yield/*.ini, SKSE messages)

		// Standard list of a region: [Standard], else the first 9 presets (pure helper; a_all = every name in that region)
		std::vector<std::string> StandardFor(const std::string& a_region, const std::vector<std::string>& a_all) const;

		std::vector<Region> regions;

		const Region* FindRegion(const std::string& a_name) const;
		const Region* RegionForAlias(const std::string& a_alias) const;
		const Region* RegionForBone(const std::string& a_bone) const;
		const Region* RegionForCollisionNode(const std::string& a_node) const;
	};

	Settings& Config();
	void LoadConfig();               // NBCPP.ini (shipped) + NBCPP/Settings.ini (yours)
	bool SaveUserSettings(std::string& a_msg);  // writes NBCPP/Settings.ini only

	// ---- paths (everything NBCPP writes is inside these, or a CBPC file with the NBCPP marker) ----
	inline const std::filesystem::path kPluginDir{ "Data/SKSE/Plugins" };
	inline const std::filesystem::path kRootDir{ "Data/SKSE/Plugins/NBCPP" };
	inline const std::filesystem::path kPresetDir{ "Data/SKSE/Plugins/NBCPP/Presets" };          // shipped
	inline const std::filesystem::path kUserPresetDir{ "Data/SKSE/Plugins/NBCPP/UserPresets" };  // yours
	inline const std::filesystem::path kRulesDir{ "Data/SKSE/Plugins/NBCPP/Rules" };              // shipped examples
	inline const std::filesystem::path kUserRulesFile{ "Data/SKSE/Plugins/NBCPP/UserRules.json" };
	inline const std::filesystem::path kManagedFile{ "Data/SKSE/Plugins/NBCPP/ManagedNPCs.json" };
	inline const std::filesystem::path kUserSettingsFile{ "Data/SKSE/Plugins/NBCPP/Settings.ini" };
	inline const std::filesystem::path kSmpDir{ "Data/SKSE/Plugins/NBCPP/SMP" };
	inline const std::filesystem::path kExportDir{ "Data/SKSE/Plugins/NBCPP/Exports" };
	inline const std::filesystem::path kHelpDir{ "Data/SKSE/Plugins/NBCPP/Help" };
	inline const std::filesystem::path kLiveDir{ "Data/SKSE/Plugins/NBCPP/Live" };          // SMP Lab live files (MO2: Overwrite)
	inline const std::filesystem::path kSmpBasesDir{ "Data/SKSE/Plugins/NBCPP/SmpBases" };  // start files for the SMP Lab
	inline const std::filesystem::path kLabDir{ "Data/SKSE/Plugins/NBCPP/SmpLab" };         // saved SMP Lab settings
	inline const std::filesystem::path kHdtDir{ "Data/SKSE/Plugins/hdtSkinnedMeshConfigs" };

	inline constexpr auto kMarker = "NBCPP generated"sv;
	inline constexpr auto kUserMarker = "NBCPP user file"sv;
	inline constexpr int kFormatVersion = 1;
}
