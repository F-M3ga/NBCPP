#pragma once

#include "SmpXml.h"
#include "Types.h"

namespace NBCPP::SMP
{
	void Init();  // after data loaded: generated-file index + events

	// Queues SMP apply/revert for every loaded NPC NBCPP may affect. Returns a short status text.
	std::string ApplyAll();
	void Schedule(const std::string& a_key, float a_delaySeconds);
	void ScheduleAll(float a_delaySeconds);

	bool Available();
	int ActiveOverrides();
	std::string LastStatus();

	struct PhysicsFile
	{
		std::string armorAddon;  // editor id or form id
		std::string file;        // as FSMP reports it
		std::string original;    // original file when NBCPP replaced it
		bool ours{ false };
		RE::FormID armaId{ 0 };
	};
	// Asks FSMP which physics file every worn item uses. a_done runs on the Papyrus thread.
	void QueryPhysicsFiles(RE::Actor* a_actor, std::function<void(std::vector<PhysicsFile>)> a_done);

	// FSMP TogglePhysics for the "who moves this" test. a_done(previousStates) on the Papyrus thread.
	void TogglePhysics(RE::Actor* a_actor, const std::vector<std::string>& a_bones, bool a_on, std::function<void(std::vector<bool>)> a_done);

	// "Data\\SKSE/Plugins/x.xml" -> "SKSE\\Plugins\\x.xml" (how FSMP paths are compared)
	std::string NormalizePath(const std::string& a_fsmpPath);

	// Original physics xml path on disk for an FSMP path (resolves NBCPP copies).
	std::filesystem::path DiskPathFor(const std::string& a_fsmpPath);

	// Does this physics file move schlong bones (file of Schlong Physics Swapper)? Cached per file.
	bool MovesGenitals(const std::string& a_fsmpPath);

	// ---- tuning helpers (pure) ----
	SmpParams Combine(const SmpParams& a, const SmpParams& b);
	std::map<std::string, Num> BoneValues(const EntryMap& a_bones, const std::string& a_bone);
	SmpXml::TuningFor MakeTuning(const std::map<std::string, SmpTuning>& a_regions);

	// ---- SMP files of the installation (for the editor and export) ----
	struct BoneBase
	{
		std::string file;                    // first file (hdtSkinnedMeshConfigs) that has the bone
		std::map<std::string, float> values; // see SmpXml::Describe
	};
	void ScanFiles();                                                // reads Data/SKSE/Plugins/hdtSkinnedMeshConfigs/*.xml
	std::vector<std::string> RegionBones(const std::string& a_region);  // dynamic bones of the region
	std::optional<BoneBase> FindBone(const std::string& a_bone);
	std::vector<std::string> FilesWithRegion(const std::string& a_region);  // file names (relative to SKSE/Plugins)
	// Writes tuned copies of every file with bones of the region to NBCPP/Exports/SMP. Returns a status line.
	void ClearBlocked();  // after loading a save
	std::string ExportRegion(const std::string& a_region, const SmpTuning& a_tuning, const std::string& a_label);
}
