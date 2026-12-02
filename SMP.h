#pragma once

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
	};
	// Asks FSMP which physics file every worn item uses. a_done runs on the Papyrus thread.
	void QueryPhysicsFiles(RE::Actor* a_actor, std::function<void(std::vector<PhysicsFile>)> a_done);

	// FSMP TogglePhysics for the "who moves this" test. a_done(previousStates) on the Papyrus thread.
	void TogglePhysics(RE::Actor* a_actor, const std::vector<std::string>& a_bones, bool a_on, std::function<void(std::vector<bool>)> a_done);

	// Original physics xml path on disk for an FSMP path (resolves NBCPP copies).
	std::filesystem::path DiskPathFor(const std::string& a_fsmpPath);
}
