// (Auto) Reset Physics - see Reset.h
#include "Reset.h"
#include "Config.h"
#include "Game.h"
#include "Integrations.h"
#include "Log.h"
#include "Papyrus.h"
#include "Util.h"

#include <cstring>

namespace NBCPP::Reset
{
	// ------------------------------------------------------------------ pure helpers
	bool AllowRound(Window& a_w, double a_now, int a_max, double a_windowSeconds, double a_pauseSeconds, bool& a_startedPause)
	{
		a_startedPause = false;
		if (a_now < a_w.pausedUntil) {
			return false;
		}
		while (!a_w.rounds.empty() && a_now - a_w.rounds.front() > a_windowSeconds) {
			a_w.rounds.pop_front();
		}
		if (a_max > 0 && static_cast<int>(a_w.rounds.size()) >= a_max) {
			a_w.pausedUntil = a_now + a_pauseSeconds;
			a_w.rounds.clear();
			a_startedPause = true;
			return false;
		}
		a_w.rounds.push_back(a_now);
		return true;
	}

	Abnormal Check(BoneTrack& a_t, const std::array<float, 3>& a_offset, double a_now, bool a_still, const Settings& a_s)
	{
		for (float v : a_offset) {
			if (!std::isfinite(v)) {
				return a_s.guardBlowout ? Abnormal::Blowout : Abnormal::None;  // NaN / infinite: physics broke
			}
		}
		const float dist = std::sqrt(a_offset[0] * a_offset[0] + a_offset[1] * a_offset[1] + a_offset[2] * a_offset[2]);
		std::array<float, 3> delta{ a_offset[0] - a_t.lastOffset[0], a_offset[1] - a_t.lastOffset[1], a_offset[2] - a_t.lastOffset[2] };
		const bool first = a_t.samples == 0;
		++a_t.samples;

		// blowout: far away from its anchor, two checks in a row (one odd frame is not enough)
		if (a_s.guardBlowout && dist > std::max(a_s.blowoutDistance, 5.0f)) {
			if (++a_t.over >= 2) {
				a_t.over = 0;
				return Abnormal::Blowout;
			}
		} else {
			a_t.over = 0;
		}

		// normal distance: quick average while learning (first 20 checks), then slow; frozen while it is far off
		const float dev = std::abs(dist - a_t.base);
		if (first) {
			a_t.base = dist;
		} else if (a_t.samples <= 20) {
			a_t.base += (dist - a_t.base) / static_cast<float>(a_t.samples);
		} else if (dev < a_s.stuckDistance * 0.5f) {
			a_t.base += (dist - a_t.base) * 0.0125f;  // ~20 s at 4 checks per second
		}

		Abnormal out = Abnormal::None;
		// jitter: many quick back-and-forth moves while the character stands still
		if (a_s.guardJitter && !first) {
			const float len = std::sqrt(delta[0] * delta[0] + delta[1] * delta[1] + delta[2] * delta[2]);
			const float dot = delta[0] * a_t.lastDelta[0] + delta[1] * a_t.lastDelta[1] + delta[2] * a_t.lastDelta[2];
			a_t.reversals.push_back(a_still && len > a_s.jitterAmount && dot < 0.0f);
			while (a_t.reversals.size() > 12) {
				a_t.reversals.pop_front();
			}
			const auto n = std::count(a_t.reversals.begin(), a_t.reversals.end(), true);
			if (n >= std::max(a_s.jitterCount, 3)) {
				a_t.reversals.clear();
				out = Abnormal::Jitter;
			}
		}
		// stuck: away from its normal place for a long time (after learning)
		if (out == Abnormal::None && a_s.guardStuck && a_t.samples > 20) {
			if (a_still && dev > a_s.stuckDistance) {
				if (a_t.stuckSince < 0.0) {
					a_t.stuckSince = a_now;
				} else if (a_now - a_t.stuckSince >= a_s.stuckSeconds) {
					a_t.stuckSince = -1.0;
					out = Abnormal::Stuck;
				}
			} else {
				a_t.stuckSince = -1.0;
			}
		}
		a_t.lastOffset = a_offset;
		a_t.lastDelta = delta;
		return out;
	}

	// ------------------------------------------------------------------ names
	const char* EventName(Event a_event)
	{
		switch (a_event) {
		case Event::SceneEnd: return "OStim scene ended";
		case Event::SceneStart: return "OStim scene started";
		case Event::SceneChange: return "OStim scene changed (new animation)";
		case Event::CellLoad: return "Cell loaded (after a loading screen)";
		case Event::SaveLoad: return "Save loaded";
		case Event::EquipBody: return "Body armor equipped / removed (slot 32 / 52)";
		case Event::MenuClose: return "Inventory / container / trade menu closed";
		case Event::BodyChange: return "RaceMenu closed (body changed)";
		case Event::Teleport: return "Teleport without a loading screen";
		case Event::FurnitureExit: return "Got up from furniture (chair, bed, ...)";
		case Event::FollowerLoaded: return "Follower appeared (3D loaded)";
		case Event::SleepWait: return "Sleep / wait menu closed";
		default: return "?";
		}
	}

	const char* EventHelp(Event a_event)
	{
		switch (a_event) {
		case Event::SceneEnd: return "After OStim redressed the characters: clears bones that kept scene forces. Waits for NBCPP's own SMP changes first.";
		case Event::SceneStart: return "Shortly after a scene starts. Characters NBCPP ignores in scenes (Softbody and OStim tab) are never reset.";
		case Event::SceneChange: return "When OStim switches to another animation. Can be often - the safety limits apply.";
		case Event::CellLoad: return "After every loading screen (doors, fast travel). Fixes physics that came along in a bad state.";
		case Event::SaveLoad: return "After loading a save. Waits until NBCPP applied its SMP files.";
		case Event::EquipBody: return "You or a follower put on / took off body armor (slot 32) or slot 52. FSMP loads the new physics itself; this resets it a few seconds later.";
		case Event::MenuClose: return "After the inventory, container, trade, gift, magic or favorites menu.";
		case Event::BodyChange: return "After RaceMenu: body sliders change bone places, the physics starts fresh from the new body.";
		case Event::Teleport: return "You moved more than 2000 units at once without a loading screen (console moveto, spells, some mods).";
		case Event::FurnitureExit: return "You or a follower got up from a chair, bed, workbench...";
		case Event::FollowerLoaded: return "A follower's body is loaded (comes into view / after a door).";
		case Event::SleepWait: return "After sleeping or waiting.";
		default: return "";
		}
	}

	const char* WhoName(Who a_who, bool a_manual)
	{
		switch (a_who) {
		case Who::Involved: return a_manual ? "Target (console / in front of you), else me" : "Those involved (else me + followers)";
		case Who::Player: return "Me";
		case Who::PlayerFollowers: return "Me + followers";
		case Who::Nearby: return "Everyone nearby";
		default: return "?";
		}
	}

	const char* WhatName(What a_what)
	{
		switch (a_what) {
		case What::Smp: return "SMP";
		case What::Cbpc: return "CBPC";
		case What::Both: return "SMP + CBPC";
		default: return "?";
		}
	}

	Settings Defaults()
	{
		Settings s;
		auto ev = [&](Event e, bool on, Who who, float delay) {
			s.events[static_cast<int>(e)] = { on, who, delay, What::Both };
		};
		ev(Event::SceneEnd, true, Who::Involved, 8.0f);
		ev(Event::SceneStart, false, Who::Involved, 3.0f);
		ev(Event::SceneChange, false, Who::Involved, 2.0f);
		ev(Event::CellLoad, true, Who::PlayerFollowers, 3.0f);
		ev(Event::SaveLoad, true, Who::PlayerFollowers, 5.0f);
		ev(Event::EquipBody, false, Who::Involved, 5.0f);
		ev(Event::MenuClose, false, Who::Player, 1.0f);
		ev(Event::BodyChange, true, Who::Player, 2.0f);
		ev(Event::Teleport, true, Who::PlayerFollowers, 2.0f);
		ev(Event::FurnitureExit, false, Who::Involved, 2.0f);
		ev(Event::FollowerLoaded, false, Who::Involved, 4.0f);
		ev(Event::SleepWait, false, Who::PlayerFollowers, 2.0f);
		return s;
	}

	namespace
	{
		const std::filesystem::path kIni = kRootDir / "Reset.ini";
		const char* kEventKeys[kEventCount] = { "SceneEnd", "SceneStart", "SceneChange", "CellLoad", "SaveLoad", "EquipBody", "MenuClose", "BodyChange", "Teleport",
			"FurnitureExit", "FollowerLoaded", "SleepWait" };
		const char* kWhoKeys[] = { "Involved", "Player", "PlayerFollowers", "Nearby" };
		const char* kWhatKeys[] = { "SMP", "CBPC", "Both" };

		std::mutex g_lock;  // settings
		Settings g_s = Defaults();

		std::mutex g_stateLock;  // everything below
		std::array<std::set<RE::FormID>, kEventCount> g_pending;
		std::map<RE::FormID, double> g_lastReset;  // automatic resets per character
		Window g_window;
		std::deque<HistoryLine> g_history;
		std::string g_status = "-";
		std::map<RE::FormID, std::map<std::string, BoneTrack>> g_tracks;  // guard
		std::map<RE::FormID, double> g_graceUntil;                         // guard waits after a reset / load
		std::atomic<bool> g_loadingSeen{ false };
		std::atomic<bool> g_sinksAdded{ false };
		std::atomic<bool> g_tickRunning{ false };
		bool g_havePos{ false };
		RE::NiPoint3 g_lastPos{};
		double g_lastPosTime{ 0.0 };
		std::map<RE::FormID, RE::NiPoint3> g_followerPos;  // main thread only

		double Now()
		{
			using namespace std::chrono;
			return duration<double>(steady_clock::now().time_since_epoch()).count();
		}

		std::string Clock()
		{
			auto t = std::time(nullptr);
			std::tm tm{};
			localtime_s(&tm, &t);
			return std::format("{:02}:{:02}:{:02}", tm.tm_hour, tm.tm_min, tm.tm_sec);
		}

		void AddHistory(const std::string& a_text)
		{
			Log::Info("Reset: " + a_text);
			std::lock_guard l(g_stateLock);
			g_history.push_back({ Clock(), a_text });
			while (g_history.size() > 40) {
				g_history.pop_front();
			}
			g_status = a_text;
		}

		void Message(const std::string& a_text)
		{
			auto args = RE::MakeFunctionArguments(RE::BSFixedString("NBCPP: " + a_text.substr(0, 90)));
			Papyrus::Call("Debug", "Notification", args, [](const RE::BSScript::Variable&) {});
		}

		std::string Bool(bool b) { return b ? "true" : "false"; }

		template <class E>
		E ParseEnum(const std::string& v, const char* const* a_keys, int a_count, E a_def)
		{
			for (int i = 0; i < a_count; ++i) {
				if (Util::IEquals(v, a_keys[i])) {
					return static_cast<E>(i);
				}
			}
			return a_def;
		}

		float ParseNum(const std::string& v, float a_def, float a_min, float a_max)
		{
			float x{};
			return Util::ParseFloat(Util::Trim(v), x) && std::isfinite(x) ? std::clamp(x, a_min, a_max) : a_def;
		}

		void SaveNow()
		{
			const auto s = Get();
			std::ostringstream o;
			o << "; " << kUserMarker << " - NBCPP (Auto) Reset Physics. Survives updates.\n"
			  << "; Who = Involved / Player / PlayerFollowers / Nearby, What = SMP / CBPC / Both, Delay in seconds\n"
			  << "[Reset]\nAutoEnabled = " << Bool(s.autoEnabled) << "\nHotkey = " << s.hotkey << "\nManualWho = " << kWhoKeys[static_cast<int>(s.manualWho)]
			  << "\nManualWhat = " << kWhatKeys[static_cast<int>(s.manualWhat)]
			  << "\n; SchlongToo = false: with Schlong Physics Swapper, schlong SMP files are never reloaded (SPS owns them)"
			  << "\nSchlongToo = " << Bool(s.schlongToo) << "\nNotifyAuto = " << Bool(s.notifyAuto) << "\nNotifyGuard = " << Bool(s.notifyGuard) << "\n";
			for (int i = 0; i < kEventCount; ++i) {
				const auto& e = s.events[i];
				o << "\n[Event." << kEventKeys[i] << "]\nOn = " << Bool(e.on) << "\nWho = " << kWhoKeys[static_cast<int>(e.who)] << "\nDelay = " << Util::FormatFloat(e.delay)
				  << "\nWhat = " << kWhatKeys[static_cast<int>(e.what)] << "\n";
			}
			o << "\n[Guard]\nBlowout = " << Bool(s.guardBlowout) << "\nJitter = " << Bool(s.guardJitter) << "\nStuck = " << Bool(s.guardStuck) << "\nFollowers = " << Bool(s.guardFollowers)
			  << "\nWhat = " << kWhatKeys[static_cast<int>(s.guardWhat)] << "\nBlowoutDistance = " << Util::FormatFloat(s.blowoutDistance) << "\nJitterAmount = " << Util::FormatFloat(s.jitterAmount)
			  << "\nJitterCount = " << s.jitterCount << "\nStuckDistance = " << Util::FormatFloat(s.stuckDistance) << "\nStuckSeconds = " << Util::FormatFloat(s.stuckSeconds) << "\n";
			o << "\n[Safety]\nMinSecondsPerCharacter = " << Util::FormatFloat(s.minGapSeconds) << "\nMaxRounds = " << s.maxPerWindow << "\nWindowSeconds = " << Util::FormatFloat(s.windowSeconds)
			  << "\nPauseMinutes = " << Util::FormatFloat(s.pauseMinutes) << "\n";
			std::string err;
			if (!Util::IsOursOrMissing(kIni, kUserMarker)) {
				Log::Issue(Log::Code::E002_FileNotOwned, "Reset.ini has no NBCPP marker - not overwritten");
			} else if (!Util::WriteTextAtomic(kIni, o.str(), err)) {
				Log::Issue(Log::Code::E003_WriteFailed, "Reset.ini: " + err);
			}
		}

		void Load()
		{
			bool opened = false;
			auto entries = Util::ParseIni(kIni, &opened);
			Settings s = Defaults();
			if (opened) {
				for (auto& e : entries) {
					const auto& k = e.key;
					const auto v = Util::Trim(e.value);
					if (Util::IEquals(e.section, "Reset")) {
						if (Util::IEquals(k, "AutoEnabled")) s.autoEnabled = Util::ParseBool(v, true);
						else if (Util::IEquals(k, "Hotkey")) s.hotkey = static_cast<std::uint32_t>(ParseNum(v, 0.0f, 0.0f, 511.0f));
						else if (Util::IEquals(k, "ManualWho")) s.manualWho = ParseEnum(v, kWhoKeys, 4, Who::Involved);
						else if (Util::IEquals(k, "ManualWhat")) s.manualWhat = ParseEnum(v, kWhatKeys, 3, What::Both);
						else if (Util::IEquals(k, "SchlongToo")) s.schlongToo = Util::ParseBool(v, false);
						else if (Util::IEquals(k, "NotifyAuto")) s.notifyAuto = Util::ParseBool(v, false);
						else if (Util::IEquals(k, "NotifyGuard")) s.notifyGuard = Util::ParseBool(v, true);
					} else if (Util::IStartsWith(e.section, "Event.")) {
						const auto name = e.section.substr(6);
						for (int i = 0; i < kEventCount; ++i) {
							if (!Util::IEquals(name, kEventKeys[i])) {
								continue;
							}
							auto& ev = s.events[i];
							if (Util::IEquals(k, "On")) ev.on = Util::ParseBool(v, ev.on);
							else if (Util::IEquals(k, "Who")) ev.who = ParseEnum(v, kWhoKeys, 4, ev.who);
							else if (Util::IEquals(k, "Delay")) ev.delay = ParseNum(v, ev.delay, 0.0f, 120.0f);
							else if (Util::IEquals(k, "What")) ev.what = ParseEnum(v, kWhatKeys, 3, ev.what);
						}
					} else if (Util::IEquals(e.section, "Guard")) {
						if (Util::IEquals(k, "Blowout")) s.guardBlowout = Util::ParseBool(v, true);
						else if (Util::IEquals(k, "Jitter")) s.guardJitter = Util::ParseBool(v, false);
						else if (Util::IEquals(k, "Stuck")) s.guardStuck = Util::ParseBool(v, false);
						else if (Util::IEquals(k, "Followers")) s.guardFollowers = Util::ParseBool(v, true);
						else if (Util::IEquals(k, "What")) s.guardWhat = ParseEnum(v, kWhatKeys, 3, What::Both);
						else if (Util::IEquals(k, "BlowoutDistance")) s.blowoutDistance = ParseNum(v, s.blowoutDistance, 5.0f, 1000.0f);
						else if (Util::IEquals(k, "JitterAmount")) s.jitterAmount = ParseNum(v, s.jitterAmount, 0.2f, 50.0f);
						else if (Util::IEquals(k, "JitterCount")) s.jitterCount = static_cast<int>(ParseNum(v, static_cast<float>(s.jitterCount), 3.0f, 12.0f));
						else if (Util::IEquals(k, "StuckDistance")) s.stuckDistance = ParseNum(v, s.stuckDistance, 1.0f, 200.0f);
						else if (Util::IEquals(k, "StuckSeconds")) s.stuckSeconds = ParseNum(v, s.stuckSeconds, 2.0f, 120.0f);
					} else if (Util::IEquals(e.section, "Safety")) {
						if (Util::IEquals(k, "MinSecondsPerCharacter")) s.minGapSeconds = ParseNum(v, s.minGapSeconds, 5.0f, 600.0f);
						else if (Util::IEquals(k, "MaxRounds")) s.maxPerWindow = static_cast<int>(ParseNum(v, static_cast<float>(s.maxPerWindow), 1.0f, 20.0f));
						else if (Util::IEquals(k, "WindowSeconds")) s.windowSeconds = ParseNum(v, s.windowSeconds, 10.0f, 1800.0f);
						else if (Util::IEquals(k, "PauseMinutes")) s.pauseMinutes = ParseNum(v, s.pauseMinutes, 1.0f, 120.0f);
					}
				}
			}
			std::lock_guard l(g_lock);
			g_s = s;
		}

		// ---------------------------------------------------------- who
		RE::Actor* Player()
		{
			return RE::PlayerCharacter::GetSingleton();
		}

		bool IsFollower(RE::Actor* a)
		{
			return a && !a->IsPlayerRef() && a->IsPlayerTeammate();
		}

		std::vector<RE::Actor*> HighActors()
		{
			std::vector<RE::Actor*> out;
			if (auto lists = RE::ProcessLists::GetSingleton()) {
				for (auto& h : lists->highActorHandles) {
					if (auto a = h.get().get()) {
						out.push_back(a);
					}
				}
			}
			return out;
		}

		void AddUnique(std::vector<RE::Actor*>& v, RE::Actor* a)
		{
			if (a && std::find(v.begin(), v.end(), a) == v.end()) {
				v.push_back(a);
			}
		}

		std::vector<RE::Actor*> PlayerAndFollowers()
		{
			std::vector<RE::Actor*> out;
			AddUnique(out, Player());
			for (auto a : HighActors()) {
				if (IsFollower(a)) {
					AddUnique(out, a);
				}
			}
			return out;
		}

		std::vector<RE::Actor*> Resolve(Event a_event, Who a_who, const std::set<RE::FormID>& a_ids)
		{
			std::vector<RE::Actor*> out;
			switch (a_who) {
			case Who::Player:
				AddUnique(out, Player());
				break;
			case Who::PlayerFollowers:
				out = PlayerAndFollowers();
				break;
			case Who::Nearby: {
				auto p = Player();
				AddUnique(out, p);
				const auto pos = p ? p->GetPosition() : RE::NiPoint3{};
				for (auto a : HighActors()) {
					if (p && a->Is3DLoaded() && pos.GetDistance(a->GetPosition()) < 4000.0f) {
						AddUnique(out, a);
					}
				}
				break;
			}
			default: {  // Involved
				std::set<RE::FormID> ids = a_ids;
				if (ids.empty() && (a_event == Event::SceneChange || a_event == Event::SceneStart)) {
					for (auto& r : Scenes::ActiveActors()) {
						ids.insert(r.id);
					}
				}
				if (ids.empty()) {
					return PlayerAndFollowers();
				}
				const bool anyone = a_event == Event::SceneEnd || a_event == Event::SceneStart || a_event == Event::SceneChange;
				for (auto id : ids) {
					auto a = RE::TESForm::LookupByID<RE::Actor>(id);
					// equip / furniture / follower events: only you and your followers (NPC outfits change all the time)
					if (a && (anyone || a->IsPlayerRef() || IsFollower(a))) {
						AddUnique(out, a);
					}
				}
				break;
			}
			}
			return out;
		}

		bool SmpBusy(RE::Actor* a)
		{
			// NBCPP is about to switch this character's SMP file: reset after it (a reload of the old file would undo it)
			return Scheduler::Pending("smp:*") || Scheduler::Pending("smp:" + Game::KeyFor(a));
		}

		// automatic reset allowed for this character now (alive, loaded, not ignored in a scene, not reset just now)
		bool AutoAllowed(RE::Actor* a, double a_now, float a_minGap)
		{
			if (!a || !a->Is3DLoaded() || a->IsDead() || Scenes::IgnoreFor(a->GetFormID())) {
				return false;
			}
			std::lock_guard l(g_stateLock);
			auto it = g_lastReset.find(a->GetFormID());
			return it == g_lastReset.end() || a_now - it->second >= a_minGap;
		}

		bool GamePausedOrLoading()
		{
			auto ui = RE::UI::GetSingleton();
			return ui && (ui->GameIsPaused() || ui->IsMenuOpen("Loading Menu"sv));
		}

		// resets the characters; returns their names
		std::string DoReset(const std::vector<RE::Actor*>& a_actors, What a_what, bool a_schlongToo, bool a_auto)
		{
			const double now = Now();
			std::string names;
			int n = 0;
			for (auto a : a_actors) {
				const bool smp = a_what != What::Cbpc, cbpc = a_what != What::Smp;
				GT::ResetPhysicsEx(a, smp, cbpc, !a_schlongToo);
				{
					std::lock_guard l(g_stateLock);
					if (a_auto) {
						g_lastReset[a->GetFormID()] = now;
					}
					g_tracks.erase(a->GetFormID());  // the guard learns the normal places again
					g_graceUntil[a->GetFormID()] = now + 5.0;
				}
				if (n < 4) {
					names += (names.empty() ? "" : ", ") + Game::NameFor(a);
				}
				++n;
			}
			if (n > 4) {
				names += std::format(" +{} more", n - 4);
			}
			return names;
		}

		// an automatic round: window / pause check, then the reset. Returns false when paused.
		bool AutoRound(const std::vector<RE::Actor*>& a_actors, What a_what, const std::string& a_reason, bool a_notify)
		{
			const auto s = Get();
			bool started = false, allowed = false;
			{
				std::lock_guard l(g_stateLock);
				allowed = AllowRound(g_window, Now(), s.maxPerWindow, s.windowSeconds, s.pauseMinutes * 60.0, started);
			}
			if (!allowed) {
				if (started) {
					const auto text = std::format("automatic resets paused for {:.0f} min - more than {} in {:.0f} s (last: {}). Something keeps breaking the physics; "
												  "the manual reset still works.",
						s.pauseMinutes, s.maxPerWindow, s.windowSeconds, a_reason);
					AddHistory(text);
					Message(std::format("automatic physics resets paused {:.0f} min (too many)", s.pauseMinutes));
				} else {
					Log::Debug("Reset: paused - skipped " + a_reason);
				}
				return false;
			}
			const auto names = DoReset(a_actors, a_what, s.schlongToo, true);
			AddHistory(std::format("{} - {} ({})", a_reason, names, WhatName(a_what)));
			if (a_notify) {
				Message("physics reset - " + a_reason);
			}
			return true;
		}

		void RunEvent(int a_ev, int a_attempt)
		{
			NBCPP_TRY_BEGIN
			const auto s = Get();
			const auto& es = s.events[a_ev];
			const auto ev = static_cast<Event>(a_ev);
			if (!s.autoEnabled || !es.on || !Config().enabled) {
				std::lock_guard l(g_stateLock);
				g_pending[a_ev].clear();
				return;
			}
			const auto id = std::format("reset:ev:{}", a_ev);
			if (GamePausedOrLoading() && a_attempt < 120) {
				Scheduler::Schedule(id, 1.0f, [a_ev, a_attempt]() { RunEvent(a_ev, a_attempt + 1); });
				return;
			}
			std::set<RE::FormID> ids;
			{
				std::lock_guard l(g_stateLock);
				ids = g_pending[a_ev];
			}
			auto actors = Resolve(ev, es.who, ids);
			const double now = Now();
			std::erase_if(actors, [&](RE::Actor* a) { return !AutoAllowed(a, now, s.minGapSeconds); });
			if (es.what != What::Cbpc && a_attempt < 8 && std::any_of(actors.begin(), actors.end(), SmpBusy)) {
				Scheduler::Schedule(id, 3.0f, [a_ev, a_attempt]() { RunEvent(a_ev, a_attempt + 1); });
				return;
			}
			{
				std::lock_guard l(g_stateLock);
				g_pending[a_ev].clear();
			}
			if (actors.empty()) {
				Log::Debug(std::string("Reset: ") + EventName(ev) + " - nobody to reset (just reset, ignored in a scene or not loaded)");
				return;
			}
			AutoRound(actors, es.what, EventName(ev), s.notifyAuto);
			NBCPP_TRY_END("Reset event")
		}

		void Trigger(Event a_event, const std::vector<RE::FormID>& a_ids)
		{
			const auto s = Get();
			const int i = static_cast<int>(a_event);
			if (!s.autoEnabled || !s.events[i].on) {
				return;
			}
			{
				std::lock_guard l(g_stateLock);
				g_pending[i].insert(a_ids.begin(), a_ids.end());
			}
			Scheduler::Schedule(std::format("reset:ev:{}", i), s.events[i].delay, [i]() { RunEvent(i, 0); });
		}

		// ---------------------------------------------------------- guard
		struct GuardBone
		{
			const char* bone;
			const char* anchor;
		};
		constexpr GuardBone kGuardBones[] = {
			{ "NPC L Breast", "NPC Spine2 [Spn2]" }, { "NPC R Breast", "NPC Spine2 [Spn2]" },
			{ "L Breast01", "NPC Spine2 [Spn2]" }, { "R Breast01", "NPC Spine2 [Spn2]" },
			{ "L Breast02", "NPC Spine2 [Spn2]" }, { "R Breast02", "NPC Spine2 [Spn2]" },
			{ "L Breast03", "NPC Spine2 [Spn2]" }, { "R Breast03", "NPC Spine2 [Spn2]" },
			{ "NPC L Butt", "NPC Pelvis [Pelv]" }, { "NPC R Butt", "NPC Pelvis [Pelv]" },
			{ "NPC Belly", "NPC Pelvis [Pelv]" }, { "HDT Belly", "NPC Pelvis [Pelv]" },
		};

		const char* AbnormalName(Abnormal a)
		{
			switch (a) {
			case Abnormal::Blowout: return "flew away (blowout)";
			case Abnormal::Jitter: return "shaking (jitter)";
			case Abnormal::Stuck: return "stuck out of place";
			default: return "ok";
			}
		}

		// offset of a bone to its anchor, divided by the character's scale; false = bone or anchor missing
		bool Offset(RE::NiAVObject* a_root, const GuardBone& a_b, std::array<float, 3>& a_out)
		{
			auto bone = a_root->GetObjectByName(RE::BSFixedString(a_b.bone));
			auto anchor = bone ? a_root->GetObjectByName(RE::BSFixedString(a_b.anchor)) : nullptr;
			if (!bone || !anchor) {
				return false;
			}
			const float scale = std::isfinite(a_root->world.scale) && a_root->world.scale > 0.1f ? a_root->world.scale : 1.0f;
			const auto& p = bone->world.translate;
			const auto& q = anchor->world.translate;
			a_out = { (p.x - q.x) / scale, (p.y - q.y) / scale, (p.z - q.z) / scale };
			return true;
		}

		void GuardActor(RE::Actor* a, const Settings& s, double now, bool a_still)
		{
			const auto id = a->GetFormID();
			auto root = a->Get3D(false);
			if (!root || a->IsDead() || Scenes::IgnoreFor(id)) {
				return;
			}
			const bool inScene = Scenes::InScene(id);
			std::string bad;
			Abnormal kind = Abnormal::None;
			{
				std::lock_guard l(g_stateLock);
				if (auto g = g_graceUntil.find(id); g != g_graceUntil.end() && now < g->second) {
					return;
				}
				auto& tracks = g_tracks[id];
				for (auto& b : kGuardBones) {
					std::array<float, 3> off{};
					if (!Offset(root, b, off)) {
						continue;
					}
					// in scenes only blowouts count (bodies move a lot there)
					const auto r = Check(tracks[b.bone], off, now, a_still && !inScene, s);
					if (r != Abnormal::None && kind == Abnormal::None) {
						kind = r;
						bad = b.bone;
					}
				}
			}
			if (kind == Abnormal::None) {
				return;
			}
			if (!AutoAllowed(a, now, s.minGapSeconds)) {
				return;
			}
			const auto reason = std::format("guard: {} {}", bad, AbnormalName(kind));
			const auto fid = id;
			const auto what = s.guardWhat;
			const bool notify = s.notifyGuard;
			{
				std::lock_guard l(g_stateLock);
				g_graceUntil[id] = now + 3.0;  // no double trigger while the reset is queued
			}
			Scheduler::Schedule(std::format("reset:guard:{:08X}", fid), 0.2f, [fid, what, reason, notify]() {
				NBCPP_TRY_BEGIN
				auto actor = RE::TESForm::LookupByID<RE::Actor>(fid);
				if (!actor || GamePausedOrLoading()) {
					return;
				}
				AutoRound({ actor }, what, reason, notify);
				NBCPP_TRY_END("Reset guard")
			});
		}

		void Tick()
		{
			NBCPP_TRY_BEGIN
			const auto s = Get();
			const double now = Now();
			auto player = Player();
			const bool guardOn = s.guardBlowout || s.guardJitter || s.guardStuck;
			const bool teleportOn = s.events[static_cast<int>(Event::Teleport)].on;
			if (!player || !Config().enabled || !s.autoEnabled || (!guardOn && !teleportOn)) {
				g_havePos = false;
			} else if (GamePausedOrLoading() || g_loadingSeen.exchange(false)) {
				g_havePos = false;  // after a loading screen the jump is a cell load, not a teleport
				std::lock_guard l(g_stateLock);
				for (auto& [id, until] : g_graceUntil) {
					until = std::max(until, now + 5.0);
				}
				g_tracks.clear();
			} else {
				const auto pos = player->GetPosition();
				const float moved = g_havePos ? pos.GetDistance(g_lastPos) : 0.0f;
				const bool jumped = g_havePos && now - g_lastPosTime < 2.0 && moved > 2000.0f;
				if (teleportOn && jumped) {
					Trigger(Event::Teleport, {});
				}
				if (jumped) {
					std::lock_guard l(g_stateLock);
					g_tracks.clear();  // bones were dragged along: learn again
				} else if (guardOn) {
					GuardActor(player, s, now, moved < 3.0f);
					if (s.guardFollowers) {
						std::map<RE::FormID, RE::NiPoint3> seen;
						for (auto a : HighActors()) {
							if (IsFollower(a) && a->Is3DLoaded()) {
								const auto fp = a->GetPosition();
								auto it = g_followerPos.find(a->GetFormID());
								const bool still = it != g_followerPos.end() && fp.GetDistance(it->second) < 3.0f;
								seen[a->GetFormID()] = fp;
								GuardActor(a, s, now, still);
							}
						}
						g_followerPos = std::move(seen);
					}
				}
				g_lastPos = pos;
				g_lastPosTime = now;
				g_havePos = true;
			}
			// forget characters that are gone
			{
				std::lock_guard l(g_stateLock);
				std::erase_if(g_graceUntil, [now](const auto& kv) { return now - kv.second > 60.0; });
				std::erase_if(g_lastReset, [now](const auto& kv) { return now - kv.second > 1800.0; });
				if (g_tracks.size() > 32) {
					g_tracks.clear();
				}
			}
			NBCPP_TRY_END("Reset tick")
			Scheduler::Schedule("reset:tick", 0.25f, []() { Tick(); });
		}

		// ---------------------------------------------------------- game events
		template <class E>
		bool IsFurnitureExit(const E* a_event)
		{
			// TESFurnitureEvent::type is an enum wrapper (kEnter = 0, kExit = 1) at 0x10 in every CommonLib version
			if constexpr (requires(const E* e) { e->type.get(); }) {
				return static_cast<std::uint32_t>(a_event->type.get()) == 1u;
			} else {
				std::uint32_t t{};
				std::memcpy(&t, reinterpret_cast<const std::byte*>(a_event) + 0x10, sizeof(t));
				return t == 1u;
			}
		}

		class Sink :
			public RE::BSTEventSink<RE::MenuOpenCloseEvent>,
			public RE::BSTEventSink<RE::TESEquipEvent>,
			public RE::BSTEventSink<RE::TESFurnitureEvent>,
			public RE::BSTEventSink<RE::TESObjectLoadedEvent>
		{
		public:
			static Sink* Get()
			{
				static Sink s;
				return &s;
			}

			RE::BSEventNotifyControl ProcessEvent(const RE::MenuOpenCloseEvent* a_event, RE::BSTEventSource<RE::MenuOpenCloseEvent>*) override
			{
				NBCPP_TRY_BEGIN
				if (a_event) {
					const std::string n = a_event->menuName.c_str() ? a_event->menuName.c_str() : "";
					if (n == "Loading Menu") {
						g_loadingSeen = true;
						if (!a_event->opening) {
							Trigger(Event::CellLoad, {});
						}
					} else if (!a_event->opening) {
						auto p = Player();
						const std::vector<RE::FormID> me = p ? std::vector<RE::FormID>{ p->GetFormID() } : std::vector<RE::FormID>{};
						if (n == "RaceSex Menu") {
							Trigger(Event::BodyChange, me);
						} else if (n == "Sleep/Wait Menu") {
							Trigger(Event::SleepWait, {});
						} else if (n == "InventoryMenu" || n == "ContainerMenu" || n == "BarterMenu" || n == "GiftMenu" || n == "MagicMenu" || n == "FavoritesMenu") {
							Trigger(Event::MenuClose, me);
						}
					}
				}
				NBCPP_TRY_END("Reset menu event")
				return RE::BSEventNotifyControl::kContinue;
			}

			RE::BSEventNotifyControl ProcessEvent(const RE::TESEquipEvent* a_event, RE::BSTEventSource<RE::TESEquipEvent>*) override
			{
				NBCPP_TRY_BEGIN
				if (a_event && a_event->actor && Reset::Get().events[static_cast<int>(Event::EquipBody)].on) {
					auto armo = RE::TESForm::LookupByID<RE::TESObjectARMO>(a_event->baseObject);
					using Slot = RE::BGSBipedObjectForm::BipedObjectSlot;
					if (armo && (armo->HasPartOf(Slot::kBody) || armo->HasPartOf(static_cast<Slot>(1u << 22)))) {
						Trigger(Event::EquipBody, { a_event->actor->GetFormID() });
					}
				}
				NBCPP_TRY_END("Reset equip event")
				return RE::BSEventNotifyControl::kContinue;
			}

			RE::BSEventNotifyControl ProcessEvent(const RE::TESFurnitureEvent* a_event, RE::BSTEventSource<RE::TESFurnitureEvent>*) override
			{
				NBCPP_TRY_BEGIN
				if (a_event && a_event->actor && IsFurnitureExit(a_event)) {
					Trigger(Event::FurnitureExit, { a_event->actor->GetFormID() });
				}
				NBCPP_TRY_END("Reset furniture event")
				return RE::BSEventNotifyControl::kContinue;
			}

			RE::BSEventNotifyControl ProcessEvent(const RE::TESObjectLoadedEvent* a_event, RE::BSTEventSource<RE::TESObjectLoadedEvent>*) override
			{
				NBCPP_TRY_BEGIN
				if (a_event && a_event->loaded && Reset::Get().events[static_cast<int>(Event::FollowerLoaded)].on) {
					// follower check on the main thread when the reset runs (Resolve: only you and followers)
					auto a = RE::TESForm::LookupByID<RE::Actor>(a_event->formID);
					if (a && !a->IsPlayerRef()) {
						Trigger(Event::FollowerLoaded, { a_event->formID });
					}
				}
				NBCPP_TRY_END("Reset loaded event")
				return RE::BSEventNotifyControl::kContinue;
			}
		};
	}

	// ------------------------------------------------------------------ public
	Settings Get()
	{
		std::lock_guard l(g_lock);
		return g_s;
	}

	void Set(const Settings& a_settings)
	{
		{
			std::lock_guard l(g_lock);
			g_s = a_settings;
		}
		Scheduler::Schedule("reset:save", 1.0f, []() { SaveNow(); });
	}

	void ReloadSettings()
	{
		Load();
	}

	void Init()
	{
		NBCPP_TRY_BEGIN
		Load();
		if (!g_sinksAdded.exchange(true)) {
			if (auto ui = RE::UI::GetSingleton()) {
				ui->AddEventSink<RE::MenuOpenCloseEvent>(Sink::Get());
			}
			if (auto holder = RE::ScriptEventSourceHolder::GetSingleton()) {
				holder->AddEventSink<RE::TESEquipEvent>(Sink::Get());
				holder->AddEventSink<RE::TESFurnitureEvent>(Sink::Get());
				holder->AddEventSink<RE::TESObjectLoadedEvent>(Sink::Get());
			}
		}
		if (!g_tickRunning.exchange(true)) {
			Scheduler::Schedule("reset:tick", 2.0f, []() { Tick(); });
		}
		const auto s = Get();
		int on = 0;
		for (auto& e : s.events) {
			on += e.on ? 1 : 0;
		}
		Log::Info(std::format("Reset: hotkey {}, automatic resets {} ({} event(s) on, guard {})", s.hotkey, s.autoEnabled ? "on" : "off", on,
			s.guardBlowout || s.guardJitter || s.guardStuck ? "on" : "off"));
		NBCPP_TRY_END("Reset::Init")
	}

	void OnGameLoaded()
	{
		{
			std::lock_guard l(g_stateLock);
			g_lastReset.clear();
			g_tracks.clear();
			g_graceUntil.clear();
			for (auto& p : g_pending) {
				p.clear();
			}
		}
		g_havePos = false;
		g_followerPos.clear();
		g_loadingSeen = true;
		Trigger(Event::SaveLoad, {});
	}

	std::string ResetNow(Who a_who, What a_what, bool a_schlongToo, const std::string& a_reason)
	{
		std::vector<RE::Actor*> actors;
		if (a_who == Who::Involved) {
			AddUnique(actors, GT::TargetActor());
			if (actors.empty()) {
				AddUnique(actors, Player());
			}
		} else {
			actors = Resolve(Event::kCount, a_who, {});
		}
		std::erase_if(actors, [](RE::Actor* a) { return !a || !a->Is3DLoaded(); });
		if (actors.empty()) {
			return "Nobody to reset (no character loaded).";
		}
		const auto names = DoReset(actors, a_what, a_schlongToo, false);
		AddHistory(std::format("{} - {} ({})", a_reason, names, WhatName(a_what)));
		return std::format("physics reset: {} ({})", names, WhatName(a_what));
	}

	std::string ResetManual()
	{
		const auto s = Get();
		return ResetNow(s.manualWho, s.manualWhat, s.schlongToo, "manual");
	}

	void OnScene(Event a_event, const std::vector<RE::FormID>& a_actors)
	{
		if (a_event == Event::SceneStart || a_event == Event::SceneEnd || a_event == Event::SceneChange) {
			Trigger(a_event, a_actors);
		}
	}

	std::string GuardTest()
	{
		std::string out;
		const auto s = Get();
		std::vector<RE::Actor*> actors;
		AddUnique(actors, Player());
		if (auto t = GT::TargetActor()) {
			AddUnique(actors, t);
		}
		const double now = Now();
		for (auto a : actors) {
			auto root = a->Get3D(false);
			out += Game::NameFor(a) + (root ? "" : " - not loaded") + "\n";
			if (!root) {
				continue;
			}
			int found = 0;
			std::lock_guard l(g_stateLock);
			auto& tracks = g_tracks[a->GetFormID()];
			for (auto& b : kGuardBones) {
				std::array<float, 3> off{};
				if (!Offset(root, b, off)) {
					continue;
				}
				++found;
				const float d = std::sqrt(off[0] * off[0] + off[1] * off[1] + off[2] * off[2]);
				auto it = tracks.find(b.bone);
				const bool learned = it != tracks.end() && it->second.samples > 20;
				std::string flag = !std::isfinite(d) ? "  BROKEN (NaN)" : d > s.blowoutDistance ? "  OVER the blowout distance" : "";
				if (learned && s.guardStuck && std::abs(d - it->second.base) > s.stuckDistance) {
					flag += "  away from normal";
				}
				out += std::format("  {}: {:.1f}{}{}\n", b.bone, d, learned ? std::format(" (normal {:.1f})", it->second.base) : std::string(" (learning)"), flag);
			}
			if (!found) {
				out += "  no breast / butt / belly physics bones found\n";
			}
			(void)now;
		}
		out += std::format("Blowout above {:.0f} units{}. Guard: blowout {}, shaking {}, stuck {}.", s.blowoutDistance,
			s.guardStuck ? std::format(", stuck = more than {:.0f} away from normal for {:.0f} s", s.stuckDistance, s.stuckSeconds) : std::string{},
			s.guardBlowout ? "on" : "off", s.guardJitter ? "on" : "off", s.guardStuck ? "on" : "off");
		return out;
	}

	std::vector<HistoryLine> History()
	{
		std::lock_guard l(g_stateLock);
		return { g_history.begin(), g_history.end() };
	}

	std::string Status()
	{
		std::lock_guard l(g_stateLock);
		return g_status;
	}

	float PausedSecondsLeft()
	{
		std::lock_guard l(g_stateLock);
		const double left = g_window.pausedUntil - Now();
		return left > 0.0 ? static_cast<float>(left) : 0.0f;
	}

	void Resume()
	{
		{
			std::lock_guard l(g_stateLock);
			g_window = {};
		}
		AddHistory("automatic resets resumed by hand");
	}
}
