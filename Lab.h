#pragma once

#include "SmpXml.h"
#include "Types.h"

// SMP Lab: tune one SMP physics xml (e.g. the schlong's MaleGenitalsSoft.xml) live on your character,
// then "bake" it into an output folder (an empty mod at the bottom of MO2) so every NPC and Schlong
// Physics Swapper use it. NBCPP never changes the original file: the base is only read, live copies go to
// NBCPP/Live (MO2: Overwrite), baked files only into the output folder you set, only files with the NBCPP marker.

namespace NBCPP::Lab
{
	// Slider group. Factors: 1 = unchanged. Optional values: empty = keep the file's value.
	struct Group
	{
		float mass{ 1.0f };
		float inertia{ 1.0f };
		float stiffness{ 1.0f };  // joint springs between the bones (lower = floppier)
		float follow{ 1.0f };     // springs to the GenitalsLag bones = how strongly it follows the animation
		float damping{ 1.0f };    // joint damping (lower = swings longer)
		std::optional<float> gravity;      // gravity-factor
		std::optional<float> bodyDamping;  // linear + angular damping of the bone (0..0.99)
		std::optional<float> up;           // how far it may bend up (radians, angularUpperX)
		std::optional<float> down;         // how far it may bend down (radians, -angularLowerX)
		std::optional<float> side;         // how far to the side (radians, +-angularZ)
		std::optional<float> rest;         // rest angle up/down (angularEquilibriumX)
		std::optional<float> lagRange;     // how far it may lag behind the animation (+-angle limits to the GenitalsLag bones)

		bool Neutral() const;
	};

	inline constexpr std::array kGroups{ "Base", "Shaft", "Scrotum" };                       // profile "Schlong"
	inline constexpr std::array kGTGroups{ "Breasts", "Butt", "Vagina", "Belly", "Thighs" };  // profile "GT" (GT Softbody body)

	struct State
	{
		std::string file{ "MaleGenitalsSoft.xml" };  // name in SKSE/Plugins/hdtSkinnedMeshConfigs
		std::string base;                            // "" = the file the game uses now, else a file in NBCPP/SmpBases
		std::map<std::string, Group> groups;         // kGroups
		std::map<std::string, std::map<std::string, Num>> expert;  // bone (or part of the name) -> param[@bodyB part] -> value
		bool noSelfCollision{ false };               // shaft ignores the listed body tags
		std::vector<std::string> selfTags{ "vagina", "brs", "belly", "anus" };
		bool collisionOff{ false };                  // test: no collision for the schlong at all
		bool invertUpDown{ false };                  // some meshes have the X axis the other way round
		bool bakeBoth{ true };                       // bake MaleGenitals.xml and MaleGenitalsSoft.xml together
		std::string profile{ "Schlong" };            // "Schlong" (SKSE/Plugins/hdtSkinnedMeshConfigs) or "GT" (meshes/actors/character/character assets)
		bool gtIgnoreSchlong{ false };               // GT: body parts do not collide with the schlong (Genitals tag)
	};
	bool IsGT(const State& a_state);
	std::vector<std::string> GroupsFor(const State& a_state);
	std::filesystem::path GameDir(const State& a_state);   // where the game's file lives (Data/...)
	std::string FsmpPrefix(const State& a_state);          // path FSMP uses for it
	std::vector<std::string> FileChoices(const State& a_state);

	State Get();
	std::string Signature(const State& a_state);  // changes whenever a setting changes
	void Set(const State& a_state);  // also autosaves NBCPP/SmpLab/_current.ini

	// ---- building ----
	struct Built
	{
		std::string text;
		std::string error;
		std::string baseName;         // shown in the menu
		int bones{ 0 }, constraints{ 0 }, shapes{ 0 };
		SmpXml::FileInfo info;        // of the result
		int gens{ 0 };                // dynamic NPC Genitals01..06 bones in the result (SPS needs 6)
		std::vector<std::string> warnings;  // analyzer findings of the result
	};
	bool ReadBase(const State& a_state, std::string& a_text, std::string& a_name, std::string& a_err);
	Built Build(const State& a_state);
	SmpXml::TuningFor MakeTuning(const State& a_state);
	std::string SiblingName(const std::string& a_file);  // MaleGenitalsSoft.xml <-> MaleGenitals.xml ("" = none)

	// ---- bases (NBCPP/SmpBases/*.xml, read only for NBCPP except copies it makes itself) ----
	std::vector<std::string> Bases();
	std::string SaveGameFileAsBase(const std::string& a_file, bool a_gt = false);  // copy of the game's file (with marker)

	// ---- live on your character ----
	std::string ApplyLive(float a_delaySeconds = 0.0f);   // thread safe, result arrives in LiveStatus()
	std::string StopLive();
	bool LiveActive();
	std::string LiveStatus();
	std::vector<std::string> PlayerFiles();  // physics files your character uses (last query)
	void RefreshPlayerFiles();

	// ---- bake into the output folder ----
	std::string Bake();
	std::string RemoveBaked();
	std::vector<std::string> BakeStatus();  // one line per baked file: active / after restart / NOT winning
	std::string OutputFolderProblem();      // empty = usable

	// ---- saved lab settings (NBCPP/SmpLab/<name>.ini, survive updates) ----
	std::vector<std::string> SavedNames();
	bool SaveAs(const std::string& a_name, std::string& a_msg);
	bool Load(const std::string& a_name, std::string& a_msg);

	void Init();          // data loaded
	void OnGameLoaded();  // re-applies live tuning after a load when it was on
}
