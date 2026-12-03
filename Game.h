#pragma once

namespace NBCPP::Game
{
	struct ActorInfo
	{
		std::string key;   // "Player", "Skyrim.esm|0A2C94" or "FF001234"
		std::string name;
		float distance{ 0.0f };
		bool female{ false };
	};

	struct Snapshot
	{
		std::vector<ActorInfo> nearby;
		ActorInfo player;
		ActorInfo console;  // empty key when nothing is selected
		std::uint64_t generation{ 0 };
	};

	// main thread only
	std::string KeyFor(RE::Actor* a_actor);
	RE::Actor* FindActor(const std::string& a_key);
	std::string NameFor(RE::Actor* a_actor);

	// Asks the main thread to refresh the nearby list (safe from any thread).
	void RequestRefresh();
	Snapshot GetSnapshot();
}

namespace NBCPP::Env
{
	bool FSMPLoaded();
	bool SPSLoaded();
	bool PPALoaded();  // Procedural Penis Animations (AccuratePenetration.dll)
	bool MenuFrameworkLoaded();
	bool OldNbppLoaded();
	bool ScriptExists(const char* a_pexName);  // Data/Scripts/<name>.pex (loose)
	bool ModuleLoaded(const char* a_dll);       // e.g. "SMPFixes.dll"
	std::string Describe();  // one line for the log/status
}
