#pragma once

// Performance (Simple tab with a Custom mode for everything): how much work NBCPP may do per frame, how many SMP
// file swaps per second, which characters get SMP, distance culling (physics off far away, back on when close),
// pauses while loading / in menus / in combat, memory, and live statistics.

namespace NBCPP::Perf
{
	enum Level : int { kLow = 0, kMedium, kHigh, kUnlimited, kCustom, kLevelCount };
	const char* LevelName(int a_level);
	const char* LevelHelp(int a_level);

	struct Settings
	{
		int level{ kHigh };
		// main thread work
		float budgetMs{ 4.0f };          // ms of NBCPP work per frame (0 = no limit, at least one job per frame)
		int smpPerSecond{ 8 };           // SMP character updates per second (0 = no limit)
		bool smpOnlyPlayerFollowers{ false };
		float smpRadius{ 0.0f };         // SMP only within this distance of the player (0 = every loaded character)
		int maxActors{ 0 };              // SMP updates / body measuring: nearest N characters (0 = no limit)
		// distance culling
		bool cullEnabled{ false };
		float cullDistance{ 4096.0f };   // physics off beyond this distance (game units; 70 units = 1 m)
		float cullHysteresis{ 512.0f };  // off at distance + this, on again below distance (no flicker at the border)
		bool cullCbpc{ true };           // CBPC bounce (CBPC collision of those bones stops with it)
		bool cullSmp{ true };            // SMP bones (FSMP TogglePhysics)
		bool cullOnlyAffected{ true };   // only characters NBCPP gives physics to
		float cullCheckSeconds{ 2.0f };
		int cullPerCheck{ 6 };           // max characters switched per check (spreads the work)
		// pauses (background work waits; your own clicks and hotkeys never wait)
		bool pauseLoading{ true };
		bool pauseMenus{ true };
		bool pauseCombat{ false };
		// memory
		bool freeCacheOnLoad{ false };   // forget measured body meshes after loading a save
		// shape mode values set by the level (Custom: edit them in the Shape tab)
		float shapeRadius{ 3000.0f };
		int shapeMaxActors{ 20 };
		int shapeSteps{ 10 };
		int shapeCollisionMode{ 2 };
		float shapeScanSeconds{ 5.0f };
	};

	Settings ForLevel(int a_level);  // the values a level uses (Custom = current values)
	Settings Get();
	// Saves NBCPP/Performance.ini. a_pushShape: also put the level's shape values into the Shape settings.
	void Set(const Settings& a_settings, bool a_pushShape);

	void Init();          // data loaded
	void OnGameLoaded();  // culled state is reset by the game

	// ---- used by SMP / Distribute / Apply (main thread) ----
	bool TakeSmpToken();                  // false: over the SMP updates per second limit, try later
	bool SmpAllowedFor(RE::Actor* a_actor);  // followers-only / radius / culled
	bool IsCulled(RE::FormID a_id);
	void CountCbpcReload();
	void CountSmpSwap();
	void RecordApplyMs(float a_ms);

	void RestoreAll();     // every culled character gets its physics back (main thread)
	std::string FreeMemory();

	struct Stats
	{
		std::uint64_t cbpcReloads{ 0 };
		std::uint64_t smpSwaps{ 0 };
		std::uint64_t smpDeferred{ 0 };   // SMP updates moved later by the per second limit
		std::uint64_t culledTotal{ 0 };
		std::uint64_t restoredTotal{ 0 };
		int culledNow{ 0 };
		float lastApplyMs{ 0.0f };
		float maxApplyMs{ 0.0f };
		bool paused{ false };
		std::string pauseReason;
	};
	Stats GetStats();
	void ResetStats();
	struct CulledInfo
	{
		std::string name;
		float distance{ 0.0f };
		bool cbpc{ false }, smp{ false };
	};
	std::vector<CulledInfo> Culled();
	std::string Status();       // one line
	std::string StatsText();    // a few lines for Self-test / Diagnose

	// pure (unit tested)
	bool CullDecision(bool a_culled, float a_distance, float a_cullDistance, float a_hysteresis);  // new culled state
	std::string ToIni(const Settings& a_s);
	Settings FromIniText(const std::string& a_text);
}
