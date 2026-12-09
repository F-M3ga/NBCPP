#pragma once

// (Auto) Reset Physics: NBCPP's own physics reset (fresh SMP simulation and / or CBPC settings), by hand (button + own
// hotkey), after game events (scene end, cell load, save load, ...) and when the guard sees abnormal physics (bones
// flying away, shaking, stuck). Independent of GT Softbody. Safety: a minimum time per character, a limit per two
// minutes (then a pause), nothing for characters NBCPP ignores in OStim scenes, every reset written to NBCPP.log.
// Settings: Data/SKSE/Plugins/NBCPP/Reset.ini (user file, survives updates).

namespace NBCPP::Reset
{
	enum class Event : int
	{
		SceneEnd = 0,
		SceneStart,
		SceneChange,
		CellLoad,
		SaveLoad,
		EquipBody,
		MenuClose,
		BodyChange,
		Teleport,
		FurnitureExit,
		FollowerLoaded,
		SleepWait,
		kCount
	};
	inline constexpr int kEventCount = static_cast<int>(Event::kCount);

	// who is reset. Involved = the characters of the event (scene, equip, furniture...), for events without characters
	// (cell load, menus...) you + followers. For the manual reset: the target (console / in front of you), else you.
	enum class Who : int { Involved = 0, Player = 1, PlayerFollowers = 2, Nearby = 3, kCount };
	enum class What : int { Smp = 0, Cbpc = 1, Both = 2, kCount };

	struct EventSettings
	{
		bool on{ false };
		Who who{ Who::Involved };
		float delay{ 3.0f };  // seconds after the event
		What what{ What::Both };
	};

	struct Settings
	{
		bool autoEnabled{ true };  // master switch for events + guard (manual always works)
		// manual
		std::uint32_t hotkey{ 0 };  // DirectX scan code, 0 = off
		Who manualWho{ Who::Involved };
		What manualWhat{ What::Both };
		bool schlongToo{ false };  // false: with Schlong Physics Swapper, schlong SMP files are never reloaded
		std::array<EventSettings, kEventCount> events{};
		// guard (player + followers)
		bool guardBlowout{ true };
		bool guardJitter{ false };
		bool guardStuck{ false };
		bool guardFollowers{ true };
		What guardWhat{ What::Both };
		float blowoutDistance{ 50.0f };  // bone further than this from its anchor bone (game units at scale 1)
		float jitterAmount{ 2.0f };      // movement per check that counts as a shake
		int jitterCount{ 8 };            // shakes (direction reversals) within 3 seconds
		float stuckDistance{ 10.0f };    // bone away from its normal place by more than this ...
		float stuckSeconds{ 8.0f };      // ... for this long
		// safety
		float minGapSeconds{ 20.0f };    // per character, automatic resets only
		int maxPerWindow{ 3 };           // automatic reset rounds per window ...
		float windowSeconds{ 120.0f };
		float pauseMinutes{ 10.0f };     // ... more = automatic resets pause this long
		bool notifyAuto{ false };        // on-screen message for event resets
		bool notifyGuard{ true };        // on-screen message when the guard resets
	};

	Settings Defaults();
	Settings Get();
	void Set(const Settings& a_settings);  // saves Reset.ini soon

	const char* EventName(Event a_event);
	const char* EventHelp(Event a_event);
	const char* WhoName(Who a_who, bool a_manual = false);
	const char* WhatName(What a_what);

	void Init();            // data loaded: settings + event sinks + check loop
	void ReloadSettings();  // after a backup restore
	void OnGameLoaded();

	// main thread. Manual reset with the manual settings (button / hotkey). Returns a short message.
	std::string ResetManual();
	std::string ResetNow(Who a_who, What a_what, bool a_schlongToo, const std::string& a_reason);

	// thread safe hooks from other parts of NBCPP
	void OnScene(Event a_event, const std::vector<RE::FormID>& a_actors);  // SceneStart / SceneEnd / SceneChange

	// main thread: what the guard measures now on you (and the target): one line per bone
	std::string GuardTest();

	struct HistoryLine
	{
		std::string time;
		std::string text;
	};
	std::vector<HistoryLine> History();  // newest last
	std::string Status();                // one line for the tab
	float PausedSecondsLeft();           // 0 = not paused
	void Resume();                       // end a pause now

	// pure helpers (tested)
	struct Window
	{
		std::deque<double> rounds;  // times (seconds) of automatic reset rounds
		double pausedUntil{ 0.0 };
	};
	// true = a round may run at a_now (and is recorded); false = paused (a_startedPause: this call started the pause)
	bool AllowRound(Window& a_w, double a_now, int a_max, double a_windowSeconds, double a_pauseSeconds, bool& a_startedPause);
	// abnormal checks for one bone: distance to its anchor (already divided by the character's scale)
	struct BoneTrack
	{
		int samples{ 0 };
		float base{ 0.0f };      // normal distance (learned)
		int over{ 0 };           // checks in a row over the blowout distance
		double stuckSince{ -1.0 };
		std::array<float, 3> lastOffset{};
		std::array<float, 3> lastDelta{};
		std::deque<bool> reversals;  // last 12 checks
	};
	enum class Abnormal : int { None = 0, Blowout, Jitter, Stuck };
	// a_offset: bone - anchor (world, divided by scale). a_still: the character stands still (jitter / stuck checks).
	Abnormal Check(BoneTrack& a_t, const std::array<float, 3>& a_offset, double a_now, bool a_still, const Settings& a_s);
}
