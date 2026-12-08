#include "SelfTest.h"
#include "Backup.h"
#include "Distribute.h"
#include "Engines.h"
#include "Notify.h"
#include "Perf.h"
#include "Presets.h"

#include "CBPCApi.h"
#include "CbpcData.h"
#include "Config.h"
#include "Diag.h"
#include "Game.h"
#include "Inspect.h"
#include "Integrations.h"
#include "Lab.h"
#include "Log.h"
#include "Papyrus.h"
#include "SMP.h"
#include "Shape.h"
#include "Util.h"

namespace NBCPP::SelfTest
{
	namespace
	{
		std::mutex g_lock;
		std::vector<Result> g_results;
		bool g_ran{ false };
		std::uint64_t g_run{ 0 };
		std::string g_live;

		std::size_t Add(const std::string& a_group, const std::string& a_name, State a_state, const std::string& a_detail)
		{
			std::lock_guard l(g_lock);
			g_results.push_back({ a_group, a_name, a_state, a_detail });
			return g_results.size() - 1;
		}

		// async answers: only accepted for the run that asked
		void Update(std::uint64_t a_run, std::size_t a_index, State a_state, const std::string& a_detail)
		{
			std::lock_guard l(g_lock);
			if (a_run == g_run && a_index < g_results.size()) {
				g_results[a_index].state = a_state;
				g_results[a_index].detail = a_detail;
			}
		}

		State FromLevel(Diag::Level a_level)
		{
			switch (a_level) {
			case Diag::Level::Ok:
			case Diag::Level::Info:
				return State::Pass;
			case Diag::Level::Warn:
				return State::Warn;
			default:
				return State::Fail;
			}
		}

		void SetLive(const std::string& s)
		{
			{
				std::lock_guard l(g_lock);
				g_live = s;
			}
			Log::Info("Self-test: " + s);
		}

		void Timeout(std::uint64_t a_run, std::size_t a_index, const std::string& a_detail)
		{
			// a Papyrus answer that never comes = the script / function is missing or broken
			Scheduler::Schedule(std::format("selftest:timeout:{}", a_index), 6.0f, [a_run, a_index, a_detail]() {
				bool waiting = false;
				{
					std::lock_guard l(g_lock);
					waiting = a_run == g_run && a_index < g_results.size() && g_results[a_index].state == State::Waiting;
				}
				if (waiting) {
					Update(a_run, a_index, State::Fail, a_detail);
				}
			});
		}

		void CheckFiles()
		{
			const auto path = kRootDir / "SelfTest.tmp";
			std::string err;
			const std::string text = std::string("# ") + std::string(kMarker) + " - self-test, deleted right away\n";
			if (Util::IsOursOrMissing(path, kMarker) && Util::WriteTextAtomic(path, text, err)) {
				std::string back;
				const bool same = Util::ReadText(path, back) && back == text;
				std::error_code ec;
				std::filesystem::remove(path, ec);
				Add("NBCPP", "Can write its own files", same ? State::Pass : State::Fail,
					same ? "SKSE\\Plugins\\NBCPP is writable (MO2: Overwrite)." : "Written but read back differently - check MO2 Overwrite / disk.");
			} else {
				Add("NBCPP", "Can write its own files", State::Fail, "Cannot write into SKSE\\Plugins\\NBCPP: " + err + " (read-only folder? antivirus?)");
			}
		}

		void CheckCbpc(std::uint64_t a_run, RE::Actor* a_player)
		{
			const bool found = CBPC::GetInterface() != nullptr;
			Add("CBPC", "CBPC found", found ? State::Pass : State::Fail, found ? "CBPC answered NBCPP." : "CBPC not loaded or too old (needs 1.8.0+). Bounce / collision presets do nothing.");
			auto& data = CbpcData::Get();
			Add("CBPC", "Body physics configs", data.knownAliases.empty() ? State::Fail : State::Pass,
				std::format("{} aliases from {} map lines.", data.knownAliases.size(), data.map.size()));
			int coll = 0;
			for (auto& c : data.collision) {
				coll += c.ours ? 0 : 1;
			}
			Add("CBPC", "Collision configs", coll > 0 ? State::Pass : State::Warn,
				coll > 0 ? std::format("{} CBPCollisionConfig file(s).", coll) : "No CBPCollisionConfig*.txt - collision presets and adaptive collision do nothing.");
			if (!found || !a_player) {
				Add("CBPC", "Per-character profiles (bounce interpolation)", State::Skip, "Needs CBPC.");
				return;
			}
			const auto idx = Add("CBPC", "Per-character profiles (bounce interpolation)", State::Waiting, "Asking CBPC ...");
			RE::Actor* act = a_player;
			auto args = RE::MakeFunctionArguments(std::move(act));
			if (!Papyrus::Call("CBPCPluginScript", "RefreshActorBounceSettings", args, [a_run, idx](const RE::BSScript::Variable&) {
					Update(a_run, idx, State::Pass, "CBPCPluginScript answers - shape mode and scene presets can work.");
				})) {
				Update(a_run, idx, State::Fail, "CBPCPluginScript.RefreshActorBounceSettings not found - update CBPC (shape mode CBPC and scene presets need it).");
			} else {
				Timeout(a_run, idx, "No answer from CBPCPluginScript - CBPC's Papyrus scripts missing?");
			}
			if (Shape::Get().enabled) {
				Add("CBPC", "Shape profiles loaded", Shape::ProfilesNeedRestart() ? State::Warn : State::Pass,
					Shape::ProfilesNeedRestart() ? "New / changed shape profiles this session: restart the game once so CBPC reads them." : "No new profiles this session.");
			}
		}

		void CheckSmp(std::uint64_t a_run, RE::Actor* a_player)
		{
			if (!Env::FSMPLoaded()) {
				Add("SMP", "Faster HDT-SMP", State::Skip, "Not installed - SMP parts of presets are off.");
				return;
			}
			Add("SMP", "Faster HDT-SMP", State::Pass, "Loaded.");
			if (!a_player) {
				return;
			}
			const auto idx = Add("SMP", "DynamicHDT answers", State::Waiting, "Asking FSMP which physics files you wear ...");
			SMP::QueryPhysicsFiles(a_player, [a_run, idx](std::vector<SMP::PhysicsFile> files) {
				Update(a_run, idx, State::Pass, std::format("{} SMP file(s) on you.", files.size()));
			});
			Timeout(a_run, idx, "No answer from DynamicHDT - FSMP's Papyrus script missing? SMP presets cannot switch files.");
			auto fsmp = Diag::ReadFsmpConfig();
			int warn = 0;
			std::string first;
			for (auto& f : fsmp.findings) {
				if (f.level == Diag::Level::Warn || f.level == Diag::Level::Bad) {
					++warn;
					if (first.empty()) {
						first = f.text;
					}
				}
			}
			Add("SMP", "FSMP settings", warn ? State::Warn : State::Pass, warn ? first : std::format("{} config file(s) read, nothing odd.", fsmp.files.size()));
		}

		void CheckShape(RE::Actor* a_player)
		{
			const auto s = Shape::Get();
			if (!s.enabled) {
				Add("Shape", "Shape mode", State::Skip, "Off (Dashboard / Adaptive Physics to Shape tab).");
			} else {
				Add("Shape", "Shape mode", State::Pass, Shape::Status());
			}
			Add("Shape", "RaceMenu body morphs", Shape::SkeeAvailable() ? State::Pass : State::Warn,
				Shape::SkeeAvailable() ? "Readable." : "Not readable - shape mode measures meshes and weight only (OBody / Body Change sliders are not seen).");
			int ok = 0, bad = 0;
			std::string firstBad;
			for (auto& b : Shape::Bodies()) {
				if (b.status.rfind("ok", 0) == 0) {
					++ok;
				} else if (b.status != "loading...") {
					++bad;
					if (firstBad.empty()) {
						firstBad = b.file + ": " + b.status;
					}
				}
			}
			if (ok + bad == 0) {
				Add("Shape", "Body meshes readable", State::Skip, s.enabled ? "None measured yet - wait a few seconds and run again." : "Shape mode off.");
			} else {
				Add("Shape", "Body meshes readable", bad ? State::Warn : State::Pass,
					bad ? std::format("{} ok, {} not readable. {} -> use the emergency mapping for it.", ok, bad, firstBad) : std::format("{} body file(s) read.", ok));
			}
			if (a_player && s.enabled) {
				if (auto info = Shape::InfoFor(a_player->GetFormID())) {
					std::string line = info->source;
					for (int z = 0; z < Shape::kZones; ++z) {
						const auto zi = static_cast<std::size_t>(z);
						if (info->size[zi] >= 0.0f) {
							line += std::format(" | {} {:.1f} step {}", Shape::ZoneName(z), info->size[zi], info->step[zi]);
						}
					}
					Add("Shape", "You are measured", info->note.empty() ? State::Pass : State::Warn, info->note.empty() ? line : line + " - " + info->note);
				} else {
					Add("Shape", "You are measured", State::Warn, "Not yet - close the menu a few seconds, then run again.");
				}
			}
			if (!s.enabled || s.collisionMode == 0) {
				Add("Shape", "Adaptive collision", State::Skip, "Off.");
			} else if (!Config().collisionEnabled) {
				Add("Shape", "Adaptive collision", State::Warn, "Collision presets are off in Settings - adaptive collision needs them on.");
			} else if (a_player) {
				if (auto c = Shape::CollisionAdaptFor(a_player->GetFormID()); c && !c->reference.empty()) {
					Add("Shape", "Adaptive collision", State::Pass,
						std::format("{} bone(s) fitted against {}. {}", c->nodes.size(), c->reference, c->signature.empty() ? "You match the reference body (no change)." : "Your collision is adapted."));
				} else {
					Add("Shape", "Adaptive collision", State::Warn, "No fit for you yet (body not readable or not measured).");
				}
			}
			if (Shape::ShapePhysicsPresent()) {
				Add("Shape", "Shape Physics mod", s.enabled && !s.yieldToShapePhysics ? State::Warn : State::Pass,
					s.enabled && !s.yieldToShapePhysics ? "Both drive the same zones - turn on 'Leave ... to the Shape Physics mod'." : "Installed; NBCPP leaves its zones to it.");
			}
		}

		void CheckGT()
		{
			std::string how;
			GT::PluginActive(GT::kPlugin, &how);
			if (!GT::Installed()) {
				Add("GT Softbody", "GT Softbody", State::Skip, std::string(GT::kPlugin) + ": " + how + ".");
				return;
			}
			Add("GT Softbody", "GT Softbody", State::Pass, std::string(GT::kPlugin) + ": " + how + ".");
			for (auto& f : GT::Checks()) {
				Add("GT Softbody", "Check", FromLevel(f.level), f.text);
			}
			const auto p = GT::UltraProblem();
			Add("GT Softbody", "GT Ultra", p.empty() ? State::Pass : State::Warn, p.empty() ? "Can be switched." : p);
		}

		void CheckScenes(std::uint64_t a_run, RE::Actor* a_player)
		{
			std::string how;
			GT::PluginActive("OStim.esp", &how);
			const std::string det = "OStim.esp: " + how + (Env::ModuleLoaded("OStim.dll") ? ", OStim.dll loaded." : ", OStim.dll not loaded.");
			if (!Scenes::OStimInstalled()) {
				Add("OStim", "OStim", State::Skip, det + " Scene integration off.");
				return;
			}
			Add("OStim", "OStim", State::Pass, det);
			const auto sc = Scenes::Get();
			Add("OStim", "Integration", sc.enabled ? State::Pass : State::Skip, sc.enabled ? "On." : "Off (Softbody and OStim tab).");
			std::string last;
			const int n = Scenes::EventsSeen(&last);
			Add("OStim", "Scene events received", n > 0 ? State::Pass : State::Warn,
				n > 0 ? std::format("{} OStim event(s), last '{}'.", n, last) : "None yet - start a scene, then run again. Still none = NBCPP cannot see scene start / end (it also checks every 5 s).");
			if (a_player) {
				const auto idx = Add("OStim", "OActor.GetThreadID", State::Waiting, "Asking OStim ...");
				RE::Actor* act = a_player;
				auto args = RE::MakeFunctionArguments(std::move(act));
				if (!Papyrus::Call("OActor", "GetThreadID", args, [a_run, idx](const RE::BSScript::Variable& v) {
						Update(a_run, idx, v.IsInt() ? State::Pass : State::Warn, v.IsInt() ? std::format("Answers (thread {}).", v.GetSInt()) : "Answers, but not with a number - other OStim version?");
					})) {
					Update(a_run, idx, State::Fail, "OActor.GetThreadID not found - this OStim version is not supported (scene detection off).");
				} else {
					Timeout(a_run, idx, "No answer from OActor.GetThreadID.");
				}
			}
			std::string why;
			const bool sw = Scenes::SmpSwitchAvailable(&why);
			Add("OStim", "3BA SMP switch", sw ? State::Pass : (sc.mode == Scenes::Mode::SwitchToSmp ? State::Fail : State::Skip), sw ? "3BA toggle spells found." : why);
		}

		void CheckOther()
		{
			const auto& cfg = Config();
			Add("NBCPP", "NBCPP on", cfg.enabled ? State::Pass : State::Warn, cfg.enabled ? "On." : "NBCPP is switched off (Dashboard).");
			Add("NBCPP", "In-game menu", Env::MenuFrameworkLoaded() ? State::Pass : State::Warn, Env::MenuFrameworkLoaded() ? "SKSE Menu Framework found." : "SKSE Menu Framework missing - only console commands.");
			const auto gt = GT::Get();
			const std::pair<const char*, std::uint32_t> keys[] = { { "NBCPP on/off", cfg.disableHotkey }, { "Ultra me", gt.ultraPlayerKey }, { "Ultra in front", gt.ultraTargetKey }, { "Reset physics", gt.resetKey } };
			std::string clash;
			std::map<std::uint32_t, std::string> used;
			for (auto& [name, key] : keys) {
				if (key == 0) {
					continue;
				}
				if (key == 41) {
					clash += std::string(name) + " uses ~ (console key). ";
				}
				if (auto it = used.find(key); it != used.end()) {
					clash += std::string(name) + " and " + it->second + " share a key. ";
				}
				used[key] = name;
			}
			Add("NBCPP", "Hotkeys", clash.empty() ? State::Pass : State::Fail, clash.empty() ? std::format("{} bound, no clash.", used.size()) : clash);
			Add("NBCPP", "SPS", Env::SPSLoaded() ? State::Pass : State::Skip, Env::SPSLoaded() ? "Found - the soft schlong SMP is left to SPS." : "Not installed.");
			const auto out = Lab::OutputFolderProblem();
			Add("NBCPP", "SMP Editor output folder", out.empty() ? State::Pass : State::Skip, out.empty() ? "Ready for Bake." : "Only needed for Bake: " + out);
			for (auto& f : Diag::CheckSetup()) {
				if (f.level == Diag::Level::Warn || f.level == Diag::Level::Bad) {
					Add("Setup", "Setup check", FromLevel(f.level), f.text);
				}
			}
		}
	}

	const char* StateText(State a_state)
	{
		switch (a_state) {
		case State::Waiting:
			return "WAIT";
		case State::Pass:
			return "PASS";
		case State::Warn:
			return "WARN";
		case State::Fail:
			return "FAIL";
		default:
			return "NOT USED";
		}
	}

	namespace
	{
		void Check14()
		{
			// Quick distribute
			const auto act = Distribute::Active();
			int groups = 0, broken = 0;
			std::string firstBroken;
			auto& lib = PresetLibrary::Get();
			for (auto& g : act.groups) {
				if (!g.enabled || !g.HasPresets()) {
					continue;
				}
				++groups;
				bool bad = g.Conditions().empty();
				for (auto& [region, p] : g.regions) {
					for (auto* n : { &p.low, &p.high }) {
						if (!n->empty() && !lib.Find(region, *n)) {
							bad = true;
						}
					}
				}
				if (bad) {
					++broken;
					if (firstBroken.empty()) {
						firstBroken = g.name;
					}
				}
			}
			if (!act.enabled || groups == 0) {
				Add("Quick distribute", "Groups in the game", State::Skip, Distribute::Status());
			} else {
				Add("Quick distribute", "Groups in the game", broken ? State::Warn : State::Pass,
					broken ? std::format("{} of {} group(s) have a problem (first: '{}'): a missing preset or a Who that matches nobody.", broken, groups, firstBroken) : Distribute::Status());
			}
			if (Distribute::PendingChanges()) {
				Add("Quick distribute", "Edited settings", State::Warn, "Changed in the menu but not distributed yet - press Distribute now.");
			}
			// Performance
			const auto ps = Perf::GetStats();
			Add("Performance", "Level and live statistics", ps.paused ? State::Warn : State::Pass, Perf::StatsText() + (ps.paused ? " (paused now: " + ps.pauseReason + ")" : ""));
			// Backups
			const auto bs = Backup::Get();
			if (!bs.enabled) {
				Add("Backups", "Automatic backups", State::Skip, "Off (Backups tab).");
			} else {
				Add("Backups", "Automatic backups", Backup::UsesOutputFolder() ? State::Pass : State::Warn,
					Backup::UsesOutputFolder() ? Backup::Status() : "On, but no usable output folder: backups go to NBCPP\\Backups (MO2 Overwrite). Set an empty output mod (SMP Editor tab).");
			}
			// Notifications
			Add("Notifications", "On-screen messages", State::Pass, Notify::Status());
			// 1.5
			Add("Futa", "Detected futa characters", State::Pass, std::format("{} known (female + schlong bones, found when they load)", Futa::Count()));
			Add("Engine per region", "Overrides", State::Pass,
				Engine::Count() ? std::format("{} character(s) with an engine override (Assign NPC Preset Directly tab){}", Engine::Count(), Env::SPSLoaded() ? "; the schlong stays with Schlong Physics Swapper" : "") :
				                  std::string("none (all regions Auto)"));
		}
	}

	void RunAll()
	{
		NBCPP_TRY_BEGIN
		std::uint64_t run;
		{
			std::lock_guard l(g_lock);
			g_results.clear();
			g_ran = true;
			run = ++g_run;
		}
		auto player = RE::PlayerCharacter::GetSingleton();
		RE::Actor* p = player && player->Is3DLoaded() ? player : nullptr;
		CheckOther();
		CheckFiles();
		CheckCbpc(run, p);
		CheckSmp(run, p);
		CheckShape(p);
		CheckGT();
		CheckScenes(run, p);
		Check14();
		Log::Info("Self-test run");
		NBCPP_TRY_END("SelfTest::RunAll")
	}

	std::vector<Result> Results()
	{
		std::lock_guard l(g_lock);
		return g_results;
	}

	bool Ran()
	{
		std::lock_guard l(g_lock);
		return g_ran;
	}

	std::string WriteReport()
	{
		std::ostringstream o;
		o << "NBCPP self-test - " << std::string(kMarker) << "\n\n";
		int pass = 0, warn = 0, fail = 0;
		for (auto& r : Results()) {
			o << std::format("[{:8}] {} / {}: {}\n", StateText(r.state), r.group, r.name, r.detail);
			pass += r.state == State::Pass;
			warn += r.state == State::Warn;
			fail += r.state == State::Fail;
		}
		o << std::format("\n{} pass, {} warn, {} fail\nLast live test: {}\n", pass, warn, fail, LastLive());
		const auto path = kRootDir / "SelfTest.txt";
		std::string err;
		if (!Util::IsOursOrMissing(path, kMarker) || !Util::WriteTextAtomic(path, o.str(), err)) {
			return "Cannot write SelfTest.txt " + err;
		}
		return "Written: SKSE\\Plugins\\NBCPP\\SelfTest.txt (MO2: Overwrite).";
	}

	const std::vector<Live>& LiveTests()
	{
		static const std::vector<Live> tests{
			{ "cbpc_off", "CBPC off 6 s", "All CBPC body physics off for 6 s. What still moves is SMP or animation." },
			{ "smp_off", "SMP off 6 s", "All SMP body physics off for 6 s. What still moves is CBPC or animation." },
			{ "both_off", "CBPC + SMP off 6 s", "Everything off: what still moves is the animation itself." },
			{ "coll_off", "Collision off 10 s", "Collision spheres of this character to 0 (CBPC reloads). Hands should go through the body." },
			{ "coll_big", "Collision x1.6 10 s", "Collision spheres 1.6x bigger (CBPC reloads). Hands should stay further out." },
			{ "shape_small", "Shape: small preset 8 s", "Puts the small CBPC preset on. Nothing changes = CBPC has not loaded the profiles (restart)." },
			{ "shape_large", "Shape: large preset 8 s", "Puts the large CBPC preset on." },
			{ "measure", "Measure again", "Re-reads body, weight and morphs and shows the result." },
			{ "ultra", "GT Ultra flip 15 s", "Ultra on (or off) for 15 s, then back. Player and unique NPCs." },
			{ "smp3ba", "3BA SMP switch 10 s", "Casts 3BA's physics toggle and switches back after 10 s." },
			{ "reset", "Reset physics", "Fresh SMP simulation (reloads every SMP file on the character)." },
			{ "jitter", "Trembling A/B test (you)", "5 s normal, 5 s schlong SMP off - result in Troubleshoot. Close the menu." },
		};
		return tests;
	}

	std::string RunLive(const std::string& a_id, RE::Actor* a_actor)
	{
		std::string msg;
		NBCPP_TRY_BEGIN
		if (!a_actor || !a_actor->Is3DLoaded()) {
			msg = "No loaded character (target the character with the console, or stand in front of it).";
			SetLive(msg);
			return msg;
		}
		const auto key = Game::KeyFor(a_actor);
		const auto name = Game::NameFor(a_actor);
		auto allRegions = [&](int what, float secs) {
			int n = 0;
			for (auto& r : Config().regions) {
				Inspect::TestRegion(key, r.name, what, secs);
				++n;
			}
			return n;
		};
		if (a_id == "cbpc_off") {
			msg = std::format("CBPC off on {} for 6 s ({} regions). Close the menu and watch.", name, allRegions(0, 6.0f));
		} else if (a_id == "smp_off") {
			msg = Env::FSMPLoaded() ? std::format("SMP off on {} for 6 s ({} regions). Close the menu and watch.", name, allRegions(1, 6.0f)) : "FSMP not installed.";
		} else if (a_id == "both_off") {
			msg = std::format("CBPC + SMP off on {} for 6 s ({} regions).", name, allRegions(2, 6.0f));
		} else if (a_id == "coll_off") {
			msg = Shape::CollisionTest(a_actor, 0.0f, 10.0f);
		} else if (a_id == "coll_big") {
			msg = Shape::CollisionTest(a_actor, 1.6f, 10.0f);
		} else if (a_id == "shape_small" || a_id == "shape_large") {
			msg = Shape::PreviewExtreme(a_actor, a_id == "shape_large", 8.0f);
		} else if (a_id == "measure") {
			Shape::MeasureNow(a_actor);
			msg = "Measuring " + name + " - see the Adaptive Physics to Shape tab (Measured characters) in a moment.";
		} else if (a_id == "ultra") {
			const auto problem = GT::UltraProblem();
			if (!problem.empty()) {
				msg = "Ultra: " + problem;
			} else {
				const bool was = GT::UltraOn(a_actor);
				msg = GT::SetUltra(a_actor, !was, false);
				const auto id = a_actor->GetFormID();
				Scheduler::Schedule(std::format("selftest:ultra:{:08X}", id), 15.0f, [id, was]() {
					if (auto a = RE::TESForm::LookupByID<RE::Actor>(id)) {
						SetLive("Ultra back: " + GT::SetUltra(a, was, false));
					}
				});
				msg += " - back in 15 s.";
			}
		} else if (a_id == "smp3ba") {
			msg = Scenes::TestSmpSwitch(a_actor, 10.0f);
		} else if (a_id == "reset") {
			msg = GT::ResetPhysics(a_actor);
		} else if (a_id == "jitter") {
			msg = Diag::StartJitter(true);
		} else {
			msg = "Unknown test " + a_id;
		}
		SetLive(msg);
		NBCPP_TRY_END("SelfTest::RunLive")
		return msg;
	}

	std::string LastLive()
	{
		std::lock_guard l(g_lock);
		return g_live;
	}
}
