#include "Perf.h"
#include "Integrations.h"
#include "Backup.h"
#include "CBPCApi.h"
#include "CbpcData.h"
#include "Config.h"
#include "Distribute.h"
#include "Engines.h"
#include "Game.h"
#include "Log.h"
#include "Notify.h"
#include "Papyrus.h"
#include "SMP.h"
#include "Shape.h"
#include "Util.h"

namespace NBCPP::Perf
{
	namespace
	{
		using Clock = std::chrono::steady_clock;
		const std::filesystem::path kPerfIni = kRootDir / "Performance.ini";
		const char* kLevelKeys[kLevelCount] = { "Low", "Medium", "High", "Unlimited", "Custom" };

		std::mutex g_lock;
		Settings g_cfg;
		Stats g_stats;
		std::atomic<bool> g_paused{ false };
		std::atomic<bool> g_started{ false };

		// SMP token bucket (main thread)
		float g_tokens{ 1.0f };
		Clock::time_point g_tokenTime{ Clock::now() };

		struct CullState
		{
			std::string name, key;
			std::vector<std::string> nodes;  // CBPC nodes stopped
			std::vector<std::string> bones;  // SMP bones switched off
			float distance{ 0.0f };
			Clock::time_point since;
		};
		std::map<RE::FormID, CullState> g_culled;  // main thread only (+ g_lock for the menu)
		std::map<RE::FormID, std::pair<bool, Clock::time_point>> g_affected;  // cache: NBCPP gives physics?

		std::string Bool(bool b) { return b ? "true" : "false"; }

		void SaveNow()
		{
			std::string text;
			{
				std::lock_guard l(g_lock);
				text = ToIni(g_cfg);
			}
			std::string err;
			if (!Util::IsOursOrMissing(kPerfIni, kUserMarker)) {
				Log::Issue(Log::Code::E002_FileNotOwned, "NBCPP/Performance.ini has no NBCPP marker - not overwritten");
			} else if (!Util::WriteTextAtomic(kPerfIni, text, err)) {
				Log::Issue(Log::Code::E003_WriteFailed, "Performance.ini: " + err);
			} else {
				Backup::Request(Backup::Trigger::Settings, "performance settings");
			}
		}

		void Tick()
		{
			Settings c;
			{
				std::lock_guard l(g_lock);
				c = g_cfg;
			}
			std::string reason;
			if (auto ui = RE::UI::GetSingleton()) {
				if (c.pauseLoading && ui->IsMenuOpen("Loading Menu"sv)) {
					reason = "loading";
				} else if (c.pauseMenus && ui->GameIsPaused()) {
					reason = "menu";
				}
			}
			if (reason.empty() && c.pauseCombat) {
				if (auto pc = RE::PlayerCharacter::GetSingleton(); pc && pc->IsInCombat()) {
					reason = "combat";
				}
			}
			g_paused = !reason.empty();
			{
				std::lock_guard l(g_lock);
				g_stats.paused = !reason.empty();
				g_stats.pauseReason = reason;
			}
			Scheduler::Schedule("perf:tick", 0.5f, []() { Tick(); });
		}

		std::vector<std::string> CbpcNodes()
		{
			std::set<std::string> nodes;
			auto& data = CbpcData::Get();
			for (auto& r : Config().regions) {
				if (r.name == "Genitals" && Env::SPSLoaded()) {
					continue;  // Schlong Physics Swapper switches the schlong between CBPC and SMP itself
				}
				for (auto& alias : data.AliasesForRegion(r.name)) {
					for (auto& n : data.NodesForAlias(alias)) {
						nodes.insert(n);
					}
				}
			}
			return { nodes.begin(), nodes.end() };
		}

		std::vector<std::string> SmpBones()
		{
			std::set<std::string> bones;
			for (auto& r : Config().regions) {
				if (r.name == "Genitals" && Env::SPSLoaded()) {
					continue;  // Schlong Physics Swapper switches the schlong between CBPC and SMP itself
				}
				for (auto& b : SMP::RegionBones(r.name)) {
					bones.insert(b);
				}
			}
			return { bones.begin(), bones.end() };
		}

		bool Affected(RE::Actor* a_actor, bool a_onlyAffected)
		{
			if (!a_onlyAffected) {
				return true;
			}
			const auto id = a_actor->GetFormID();
			const auto now = Clock::now();
			if (auto it = g_affected.find(id); it != g_affected.end() && now - it->second.second < std::chrono::seconds(30)) {
				return it->second.first;
			}
			bool yes = !Distribute::EffectiveFor(a_actor).empty();
			if (!yes) {
				if (auto info = Shape::InfoFor(id); info && Shape::Get().enabled) {
					for (auto st : info->step) {
						yes |= st >= 0;
					}
				}
			}
			if (g_affected.size() > 500) {
				g_affected.clear();
			}
			g_affected[id] = { yes, now };
			return yes;
		}

		void CullActor(RE::Actor* a_actor, const Settings& c, float a_distance)
		{
			CullState st;
			st.name = Game::NameFor(a_actor);
			st.key = Game::KeyFor(a_actor);
			st.distance = a_distance;
			st.since = Clock::now();
			if (c.cullCbpc) {
				if (auto cbpc = CBPC::GetInterface()) {
					st.nodes = CbpcNodes();
					for (auto& n : st.nodes) {
						cbpc->StopPhysics(a_actor, n.c_str());
					}
				}
			}
			if (c.cullSmp && SMP::Available()) {
				st.bones = SmpBones();
				if (!st.bones.empty()) {
					SMP::TogglePhysics(a_actor, st.bones, false, [](std::vector<bool>) {});
				}
			}
			Notify::Send(Notify::Type::Culling, a_actor, std::format("NBCPP: {} - physics off ({:.0f} units away)", st.name, a_distance));
			std::lock_guard l(g_lock);
			g_culled[a_actor->GetFormID()] = std::move(st);
			++g_stats.culledTotal;
			g_stats.culledNow = static_cast<int>(g_culled.size());
		}

		void RestoreActor(RE::FormID a_id, RE::Actor* a_actor, bool a_notify)
		{
			CullState st;
			{
				std::lock_guard l(g_lock);
				auto it = g_culled.find(a_id);
				if (it == g_culled.end()) {
					return;
				}
				st = std::move(it->second);
				g_culled.erase(it);
				++g_stats.restoredTotal;
				g_stats.culledNow = static_cast<int>(g_culled.size());
			}
			if (!a_actor) {
				return;
			}
			if (!st.nodes.empty()) {
				if (auto cbpc = CBPC::GetInterface()) {
					for (auto& n : st.nodes) {
						cbpc->StartPhysics(a_actor, n.c_str());
					}
				}
			}
			if (!st.bones.empty()) {
				SMP::TogglePhysics(a_actor, st.bones, true, [](std::vector<bool>) {});
			}
			SMP::Schedule(st.key, 1.0f);  // SMP updates were skipped while culled
			Engine::Reapply(a_id, 0.5f);   // engine-per-region overrides again
			if (a_notify) {
				Notify::Send(Notify::Type::Culling, a_actor, std::format("NBCPP: {} - physics on again", st.name));
			}
		}

		void CullCheck()
		{
			Settings c;
			{
				std::lock_guard l(g_lock);
				c = g_cfg;
			}
			if (!c.cullEnabled || !Config().enabled) {
				RestoreAll();
				return;  // Set() starts the loop again
			}
			auto player = RE::PlayerCharacter::GetSingleton();
			auto lists = RE::ProcessLists::GetSingleton();
			if (player && lists) {
				const auto ppos = player->GetPosition();
				int actions = 0;
				std::set<RE::FormID> seen;
				for (auto& h : lists->highActorHandles) {
					auto a = h.get().get();
					if (!a || a == player || !a->Is3DLoaded()) {
						continue;
					}
					const auto id = a->GetFormID();
					seen.insert(id);
					const float d = ppos.GetDistance(a->GetPosition());
					bool culled = false;
					{
						std::lock_guard l(g_lock);
						if (auto it = g_culled.find(id); it != g_culled.end()) {
							culled = true;
							it->second.distance = d;
						}
					}
					const bool want = CullDecision(culled, d, c.cullDistance, c.cullHysteresis);
					if (want == culled || actions >= c.cullPerCheck) {
						continue;
					}
					if (want && Scenes::IgnoreFor(id)) {
						continue;  // complete ignore in OStim scenes: never switch a scene character off
					}
					if (want) {
						if (a->IsDead() || !Affected(a, c.cullOnlyAffected)) {
							continue;
						}
						CullActor(a, c, d);
					} else {
						RestoreActor(id, a, true);
					}
					++actions;
				}
				// characters that left the high process: forget them after a while (the game rebuilds their physics)
				std::vector<RE::FormID> drop;
				{
					std::lock_guard l(g_lock);
					for (auto& [id, st] : g_culled) {
						if (!seen.count(id) && Clock::now() - st.since > std::chrono::minutes(5)) {
							drop.push_back(id);
						}
					}
				}
				for (auto id : drop) {
					RestoreActor(id, RE::TESForm::LookupByID<RE::Actor>(id), false);
				}
			}
			Scheduler::Schedule("cull:check", c.cullCheckSeconds, []() { CullCheck(); });
		}

		void StartLoops()
		{
			Scheduler::Schedule("perf:tick", 0.5f, []() { Tick(); });
			Settings c = Get();
			if (c.cullEnabled) {
				Scheduler::Schedule("cull:check", c.cullCheckSeconds, []() { CullCheck(); });
			}
		}
	}

	const char* LevelName(int a_level)
	{
		return a_level >= 0 && a_level < kLevelCount ? kLevelKeys[a_level] : "?";
	}

	const char* LevelHelp(int a_level)
	{
		switch (a_level) {
		case kLow: return "Weak PCs / big battles: little work per frame, SMP only for you and your followers nearby, physics off beyond 2048 units, shape mode light.";
		case kMedium: return "Normal PCs: moderate limits, physics off beyond 3072 units.";
		case kHigh: return "Good PCs (default): small limits that you will not notice, no culling.";
		case kUnlimited: return "No limits at all: everything as fast as possible (only pauses while loading).";
		case kCustom: return "Your own values - every setting below can be changed.";
		default: return "";
		}
	}

	Settings ForLevel(int a_level)
	{
		Settings s;
		s.level = a_level;
		switch (a_level) {
		case kLow:
			s.budgetMs = 1.0f;
			s.smpPerSecond = 2;
			s.smpOnlyPlayerFollowers = true;
			s.smpRadius = 2048.0f;
			s.maxActors = 6;
			s.cullEnabled = true;
			s.cullDistance = 2048.0f;
			s.cullHysteresis = 384.0f;
			s.cullPerCheck = 4;
			s.pauseCombat = true;
			s.freeCacheOnLoad = true;
			s.shapeRadius = 1500.0f;
			s.shapeMaxActors = 6;
			s.shapeSteps = 5;
			s.shapeCollisionMode = 1;
			s.shapeScanSeconds = 10.0f;
			break;
		case kMedium:
			s.budgetMs = 2.0f;
			s.smpPerSecond = 4;
			s.smpRadius = 4096.0f;
			s.maxActors = 12;
			s.cullEnabled = true;
			s.cullDistance = 3072.0f;
			s.cullHysteresis = 512.0f;
			s.shapeRadius = 2500.0f;
			s.shapeMaxActors = 12;
			s.shapeSteps = 8;
			s.shapeCollisionMode = 2;
			s.shapeScanSeconds = 7.0f;
			break;
		case kUnlimited:
			s.budgetMs = 0.0f;
			s.smpPerSecond = 0;
			s.smpRadius = 0.0f;
			s.maxActors = 0;
			s.cullEnabled = false;
			s.pauseMenus = false;
			s.cullPerCheck = 50;
			s.shapeRadius = 6000.0f;
			s.shapeMaxActors = 50;
			s.shapeSteps = 20;
			s.shapeCollisionMode = 2;
			s.shapeScanSeconds = 3.0f;
			break;
		case kCustom: {
			s = Get();
			s.level = kCustom;
			break;
		}
		case kHigh:
		default:
			s.level = kHigh;
			break;  // the struct defaults are the High level
		}
		return s;
	}

	Settings Get()
	{
		std::lock_guard l(g_lock);
		return g_cfg;
	}

	void Set(const Settings& a_settings, bool a_pushShape)
	{
		Settings s = a_settings;
		s.level = std::clamp(s.level, 0, kLevelCount - 1);
		s.budgetMs = std::clamp(s.budgetMs, 0.0f, 50.0f);
		s.smpPerSecond = std::clamp(s.smpPerSecond, 0, 100);
		s.smpRadius = std::clamp(s.smpRadius, 0.0f, 50000.0f);
		s.maxActors = std::clamp(s.maxActors, 0, 200);
		s.cullDistance = std::clamp(s.cullDistance, 256.0f, 50000.0f);
		s.cullHysteresis = std::clamp(s.cullHysteresis, 0.0f, 5000.0f);
		s.cullCheckSeconds = std::clamp(s.cullCheckSeconds, 0.5f, 30.0f);
		s.cullPerCheck = std::clamp(s.cullPerCheck, 1, 100);
		s.shapeRadius = std::clamp(s.shapeRadius, 200.0f, 20000.0f);
		s.shapeMaxActors = std::clamp(s.shapeMaxActors, 1, 100);
		s.shapeSteps = std::clamp(s.shapeSteps, 1, 50);
		s.shapeCollisionMode = std::clamp(s.shapeCollisionMode, 0, 2);
		s.shapeScanSeconds = std::clamp(s.shapeScanSeconds, 1.0f, 120.0f);
		bool cullWas = false;
		{
			std::lock_guard l(g_lock);
			cullWas = g_cfg.cullEnabled;
			g_cfg = s;
		}
		Scheduler::SetBudgetMs(s.budgetMs);
		Scheduler::Schedule("perf:save", 1.0f, []() { SaveNow(); });
		if (a_pushShape) {
			auto sh = Shape::Get();
			sh.radius = s.shapeRadius;
			sh.maxActors = s.shapeMaxActors;
			sh.steps = s.shapeSteps;
			sh.collisionMode = s.shapeCollisionMode;
			sh.scanSeconds = s.shapeScanSeconds;
			Shape::Set(sh);
		}
		if (s.cullEnabled && !cullWas) {
			Scheduler::Schedule("cull:check", 0.5f, []() { CullCheck(); });
		} else if (!s.cullEnabled && cullWas) {
			Scheduler::Schedule("cull:restore", 0.1f, []() { RestoreAll(); });
		}
	}

	void Init()
	{
		NBCPP_TRY_BEGIN
		std::string text;
		Settings s;
		if (Util::ReadText(kPerfIni, text)) {
			s = FromIniText(text);
		}
		{
			std::lock_guard l(g_lock);
			g_cfg = s;
		}
		Scheduler::SetBudgetMs(s.budgetMs);
		Scheduler::SetPausePredicate([]() { return g_paused.load(); });
		if (!g_started.exchange(true)) {
			StartLoops();
		}
		Log::Info(Status());
		NBCPP_TRY_END("Perf::Init")
	}

	void OnGameLoaded()
	{
		{
			std::lock_guard l(g_lock);
			g_culled.clear();  // the game rebuilt every character's physics
			g_stats.culledNow = 0;
		}
		g_affected.clear();
		if (Get().freeCacheOnLoad) {
			Shape::ClearBodyCache();
		}
	}

	bool TakeSmpToken()
	{
		const int rate = Get().smpPerSecond;
		if (rate <= 0) {
			return true;
		}
		const auto now = Clock::now();
		const float dt = std::chrono::duration<float>(now - g_tokenTime).count();
		g_tokenTime = now;
		g_tokens = std::min(static_cast<float>(rate), g_tokens + dt * static_cast<float>(rate));
		if (g_tokens >= 1.0f) {
			g_tokens -= 1.0f;
			return true;
		}
		std::lock_guard l(g_lock);
		++g_stats.smpDeferred;
		return false;
	}

	bool SmpAllowedFor(RE::Actor* a_actor)
	{
		if (!a_actor) {
			return false;
		}
		auto player = RE::PlayerCharacter::GetSingleton();
		if (a_actor == player) {
			return true;
		}
		Settings c;
		{
			std::lock_guard l(g_lock);
			c = g_cfg;
			if (auto it = g_culled.find(a_actor->GetFormID()); it != g_culled.end() && !it->second.bones.empty()) {
				return false;
			}
		}
		if (c.smpOnlyPlayerFollowers && !a_actor->IsPlayerTeammate()) {
			return false;
		}
		if (c.smpRadius > 0.0f && player && player->GetPosition().GetDistance(a_actor->GetPosition()) > c.smpRadius) {
			return false;
		}
		return true;
	}

	bool IsCulled(RE::FormID a_id)
	{
		std::lock_guard l(g_lock);
		return g_culled.count(a_id) > 0;
	}

	void CountCbpcReload()
	{
		std::lock_guard l(g_lock);
		++g_stats.cbpcReloads;
	}

	void CountSmpSwap()
	{
		std::lock_guard l(g_lock);
		++g_stats.smpSwaps;
	}

	void RecordApplyMs(float a_ms)
	{
		std::lock_guard l(g_lock);
		g_stats.lastApplyMs = a_ms;
		g_stats.maxApplyMs = std::max(g_stats.maxApplyMs, a_ms);
	}

	void RestoreAll()
	{
		std::vector<RE::FormID> ids;
		{
			std::lock_guard l(g_lock);
			for (auto& [id, st] : g_culled) {
				ids.push_back(id);
			}
		}
		for (auto id : ids) {
			RestoreActor(id, RE::TESForm::LookupByID<RE::Actor>(id), false);
		}
	}

	std::string FreeMemory()
	{
		Shape::ClearBodyCache();
		g_affected.clear();
		return "Freed the measured body meshes (they are read again when needed).";
	}

	Stats GetStats()
	{
		std::lock_guard l(g_lock);
		return g_stats;
	}

	void ResetStats()
	{
		{
			std::lock_guard l(g_lock);
			const auto culledNow = g_stats.culledNow;
			const bool paused = g_stats.paused;
			const auto reason = g_stats.pauseReason;
			g_stats = Stats{};
			g_stats.culledNow = culledNow;
			g_stats.paused = paused;
			g_stats.pauseReason = reason;
		}
		Scheduler::ResetStats();
	}

	std::vector<CulledInfo> Culled()
	{
		std::lock_guard l(g_lock);
		std::vector<CulledInfo> out;
		for (auto& [id, st] : g_culled) {
			out.push_back({ st.name, st.distance, !st.nodes.empty(), !st.bones.empty() });
		}
		return out;
	}

	std::string Status()
	{
		const auto c = Get();
		return std::format("Performance: {} (budget {}, SMP {}/s, culling {})", LevelName(c.level), c.budgetMs > 0 ? std::format("{:.1f} ms/frame", c.budgetMs) : std::string("no limit"),
			c.smpPerSecond > 0 ? std::to_string(c.smpPerSecond) : std::string("no limit"), c.cullEnabled ? std::format("beyond {:.0f} units", c.cullDistance) : std::string("off"));
	}

	std::string StatsText()
	{
		const auto s = GetStats();
		const auto q = Scheduler::GetStats();
		return std::format("{}\nWork per frame: last {:.2f} ms, max {:.2f} ms, {} jobs, {} moved to a later frame, {} waiting{}\n"
						   "CBPC reloads: {}, SMP swaps: {} ({} delayed by the limit), last apply {:.1f} ms (max {:.1f})\n"
						   "Culling: {} character(s) off now, {} switched off / {} on since start",
			Status(), q.lastDrainMs, q.maxDrainMs, q.jobs, q.deferred, q.waiting + q.ready, s.paused ? " - PAUSED (" + s.pauseReason + ")" : std::string{},
			s.cbpcReloads, s.smpSwaps, s.smpDeferred, s.lastApplyMs, s.maxApplyMs, s.culledNow, s.culledTotal, s.restoredTotal);
	}

	bool CullDecision(bool a_culled, float a_distance, float a_cullDistance, float a_hysteresis)
	{
		if (!std::isfinite(a_distance)) {
			return a_culled;
		}
		if (a_culled) {
			return a_distance >= a_cullDistance;  // back on only when clearly closer
		}
		return a_distance > a_cullDistance + std::max(a_hysteresis, 0.0f);
	}

	std::string ToIni(const Settings& s)
	{
		std::ostringstream o;
		o << "; " << kUserMarker << " - NBCPP performance (menu: Performance). Survives updates.\n";
		o << "[Performance]\nLevel = " << LevelName(s.level) << "\nBudgetMs = " << Util::FormatFloat(s.budgetMs) << "\nSmpPerSecond = " << s.smpPerSecond
		  << "\nSmpOnlyPlayerFollowers = " << Bool(s.smpOnlyPlayerFollowers) << "\nSmpRadius = " << Util::FormatFloat(s.smpRadius) << "\nMaxActors = " << s.maxActors
		  << "\n\n[Culling]\nEnabled = " << Bool(s.cullEnabled) << "\nDistance = " << Util::FormatFloat(s.cullDistance) << "\nHysteresis = " << Util::FormatFloat(s.cullHysteresis)
		  << "\nCBPC = " << Bool(s.cullCbpc) << "\nSMP = " << Bool(s.cullSmp) << "\nOnlyAffected = " << Bool(s.cullOnlyAffected) << "\nCheckSeconds = " << Util::FormatFloat(s.cullCheckSeconds)
		  << "\nPerCheck = " << s.cullPerCheck << "\n\n[Pause]\nLoading = " << Bool(s.pauseLoading) << "\nMenus = " << Bool(s.pauseMenus) << "\nCombat = " << Bool(s.pauseCombat)
		  << "\n\n[Memory]\nFreeCacheOnLoad = " << Bool(s.freeCacheOnLoad) << "\n\n[Shape]\nRadius = " << Util::FormatFloat(s.shapeRadius) << "\nMaxActors = " << s.shapeMaxActors
		  << "\nSteps = " << s.shapeSteps << "\nCollisionMode = " << s.shapeCollisionMode << "\nScanSeconds = " << Util::FormatFloat(s.shapeScanSeconds) << "\n";
		return o.str();
	}

	Settings FromIniText(const std::string& a_text)
	{
		Settings s;
		std::istringstream in(a_text);
		std::string line, section;
		auto f = [](const std::string& v, float d) {
			float x{};
			return Util::ParseFloat(Util::Trim(v), x) && std::isfinite(x) ? x : d;
		};
		auto i = [&](const std::string& v, int d) { return static_cast<int>(f(v, static_cast<float>(d))); };
		while (std::getline(in, line)) {
			if (!line.empty() && line.back() == '\r') {
				line.pop_back();
			}
			auto t = Util::Trim(line);
			if (t.empty() || t[0] == ';' || t[0] == '#') {
				continue;
			}
			if (t.front() == '[' && t.back() == ']') {
				section = Util::Trim(t.substr(1, t.size() - 2));
				continue;
			}
			const auto eq = t.find('=');
			if (eq == std::string::npos) {
				continue;
			}
			const auto k = Util::Trim(t.substr(0, eq));
			const auto v = Util::Trim(t.substr(eq + 1));
			auto is = [&](const char* sec, const char* key) { return Util::IEquals(section, sec) && Util::IEquals(k, key); };
			if (is("Performance", "Level")) {
				for (int l = 0; l < kLevelCount; ++l) {
					if (Util::IEquals(v, kLevelKeys[l])) {
						s.level = l;
					}
				}
			} else if (is("Performance", "BudgetMs")) s.budgetMs = std::clamp(f(v, 4), 0.0f, 50.0f);
			else if (is("Performance", "SmpPerSecond")) s.smpPerSecond = std::clamp(i(v, 8), 0, 100);
			else if (is("Performance", "SmpOnlyPlayerFollowers")) s.smpOnlyPlayerFollowers = Util::ParseBool(v, false);
			else if (is("Performance", "SmpRadius")) s.smpRadius = std::clamp(f(v, 0), 0.0f, 50000.0f);
			else if (is("Performance", "MaxActors")) s.maxActors = std::clamp(i(v, 0), 0, 200);
			else if (is("Culling", "Enabled")) s.cullEnabled = Util::ParseBool(v, false);
			else if (is("Culling", "Distance")) s.cullDistance = std::clamp(f(v, 4096), 256.0f, 50000.0f);
			else if (is("Culling", "Hysteresis")) s.cullHysteresis = std::clamp(f(v, 512), 0.0f, 5000.0f);
			else if (is("Culling", "CBPC")) s.cullCbpc = Util::ParseBool(v, true);
			else if (is("Culling", "SMP")) s.cullSmp = Util::ParseBool(v, true);
			else if (is("Culling", "OnlyAffected")) s.cullOnlyAffected = Util::ParseBool(v, true);
			else if (is("Culling", "CheckSeconds")) s.cullCheckSeconds = std::clamp(f(v, 2), 0.5f, 30.0f);
			else if (is("Culling", "PerCheck")) s.cullPerCheck = std::clamp(i(v, 6), 1, 100);
			else if (is("Pause", "Loading")) s.pauseLoading = Util::ParseBool(v, true);
			else if (is("Pause", "Menus")) s.pauseMenus = Util::ParseBool(v, true);
			else if (is("Pause", "Combat")) s.pauseCombat = Util::ParseBool(v, false);
			else if (is("Memory", "FreeCacheOnLoad")) s.freeCacheOnLoad = Util::ParseBool(v, false);
			else if (is("Shape", "Radius")) s.shapeRadius = std::clamp(f(v, 3000), 200.0f, 20000.0f);
			else if (is("Shape", "MaxActors")) s.shapeMaxActors = std::clamp(i(v, 20), 1, 100);
			else if (is("Shape", "Steps")) s.shapeSteps = std::clamp(i(v, 10), 1, 50);
			else if (is("Shape", "CollisionMode")) s.shapeCollisionMode = std::clamp(i(v, 2), 0, 2);
			else if (is("Shape", "ScanSeconds")) s.shapeScanSeconds = std::clamp(f(v, 5), 1.0f, 120.0f);
		}
		return s;
	}
}
