#pragma once

#include "SmpXml.h"

// Troubleshooting tools (read only, except the report NBCPP writes into its own folder):
// SMP xml analyzer, physics file check, FSMP settings, setup checks and the jitter meter.

namespace NBCPP::Diag
{
	enum class Level : std::uint8_t { Ok, Info, Warn, Bad };
	struct Finding
	{
		Level level{ Level::Info };
		std::string text;
	};

	// ---- SMP xml ----
	int GenitalDynamicCount(const SmpXml::FileInfo& a_info);  // dynamic NPC Genitals01..06
	std::string Fingerprint(const std::string& a_text, const SmpXml::FileInfo& a_info);
	std::vector<Finding> AnalyzeXml(const SmpXml::FileInfo& a_info, const std::string& a_fileName);

	struct FileCheck
	{
		std::string name;         // MaleGenitalsSoft.xml
		bool found{ false };
		std::string fingerprint;  // "NBCPP Lab", "SPS style", "GT Softbody / lag bones", ...
		int dynamic{ 0 }, gens{ 0 }, constraints{ 0 };
		std::vector<Finding> findings;
	};
	std::vector<FileCheck> CheckSmpFiles();  // the genital SMP files the game sees (MO2: the winning file)

	// ---- FSMP settings (configs.json / configs.xml) ----
	struct FsmpConfig
	{
		std::vector<std::string> files;                          // found config files
		std::vector<std::pair<std::string, std::string>> values;  // interesting keys
		std::vector<Finding> findings;
	};
	FsmpConfig ReadFsmpConfig();

	// ---- other mods / CBPC setup ----
	std::vector<Finding> CheckSetup();

	// ---- jitter meter (your character) ----
	struct JitterBone
	{
		std::string bone;
		int samples{ 0 };
		float reversals{ 0.0f };  // share of movements that turn around the next frame (0..1, high = trembling)
		float step{ 0.0f };       // average movement per frame (game units)
		float range{ 0.0f };      // largest distance moved (game units)
	};
	struct JitterPhase
	{
		std::string label;
		float seconds{ 0.0f };
		float fps{ 0.0f };
		int hitches{ 0 };  // frames longer than 100 ms
		float worstMs{ 0.0f };
		std::vector<JitterBone> bones;
		bool jitter{ false };
	};
	struct JitterResult
	{
		bool valid{ false };
		std::vector<JitterPhase> phases;  // normal, (SMP off)
		std::string verdict;
	};
	// a_ab: 5 s normal, then 5 s with the genital SMP switched off (FSMP TogglePhysics), then on again.
	// Starts once the menu is closed (the game must run).
	std::string StartJitter(bool a_ab, float a_seconds = 5.0f);
	void StopJitter();
	bool JitterRunning();
	std::string JitterProgress();
	JitterResult LastJitter();
	// pure analysis (unit testable): positions per frame (pelvis space) -> bone stats
	JitterBone AnalyzeTrack(const std::string& a_bone, const std::vector<std::array<float, 3>>& a_positions);

	// Writes NBCPP/Diagnose.txt (MO2: Overwrite) with everything above. Returns a status line.
	std::string WriteDiagnose();
	const char* LevelTag(Level a_level);
}
