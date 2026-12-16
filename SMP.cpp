#include "SMP.h"
#include "Yield.h"
#include "Shape.h"
#include "Config.h"
#include "Backup.h"
#include "Data.h"
#include "Distribute.h"
#include "Engines.h"
#include "Integrations.h"
#include "Lab.h"
#include "Notify.h"
#include "Perf.h"
#include "Game.h"
#include "Log.h"
#include "Papyrus.h"
#include "SmpXml.h"
#include "Util.h"

namespace NBCPP::SMP
{
	SmpParams Combine(const SmpParams& a, const SmpParams& b)
	{
		SmpParams r;
		r.weight = a.weight * b.weight;
		r.gravity = a.gravity * b.gravity;
		r.damping = a.damping * b.damping;
		r.stiffness = a.stiffness * b.stiffness;
		r.range = a.range * b.range;
		r.frozen = a.frozen || b.frozen;
		return r;
	}

	std::map<std::string, Num> BoneValues(const EntryMap& a_bones, const std::string& a_bone)
	{
		// "*" = every bone of the region, otherwise a part of the bone name; the longest match wins
		std::map<std::string, std::pair<int, Num>> chosen;
		for (auto& [sel, params] : a_bones) {
			int spec = -1;
			if (sel == "*") {
				spec = 0;
			} else if (Util::IEquals(sel, a_bone)) {
				spec = 1000;
			} else if (Util::IContains(a_bone, sel)) {
				spec = static_cast<int>(sel.size());
			}
			if (spec < 0) {
				continue;
			}
			for (auto& [p, e] : params) {
				auto it = chosen.find(p);
				if (it == chosen.end() || spec >= it->second.first) {
					chosen[p] = { spec, e.w100 };
				}
			}
		}
		std::map<std::string, Num> out;
		for (auto& [p, v] : chosen) {
			out[p] = v.second;
		}
		return out;
	}

	SmpXml::TuningFor MakeTuning(const std::map<std::string, SmpTuning>& a_regions)
	{
		return [a_regions](const std::string& a_bone, SmpXml::BoneTuning& a_out) {
			auto region = Config().RegionForBone(a_bone);
			if (!region) {
				return false;
			}
			auto it = a_regions.find(region->name);
			if (it == a_regions.end()) {
				return false;
			}
			a_out.mult = it->second.mult;
			a_out.values = BoneValues(it->second.bones, a_bone);
			return true;
		};
	}

	namespace
	{
		using RegionParams = std::map<std::string, SmpTuning>;  // only non-neutral regions

		std::mutex g_indexLock;
		std::map<std::string, std::string> g_index;  // lower(generated rel path) -> original rel path

		std::mutex g_stateLock;
		std::set<std::string> g_overridden;  // keys that currently use an NBCPP physics file
		std::set<std::string> g_warned;
		std::string g_lastStatus = "Not used yet";
		std::atomic<int> g_applied{ 0 };
		std::atomic<int> g_failed{ 0 };
		std::mutex g_genLock;
		std::atomic<bool> g_eventsRegistered{ false };

		const std::string kGeneratedPrefix = "SKSE\\Plugins\\NBCPP\\SMP\\";
		const std::string kLivePrefix = "SKSE\\Plugins\\NBCPP\\Live\\";

		void SetStatus(const std::string& s)
		{
			std::lock_guard l(g_stateLock);
			g_lastStatus = s;
		}

		bool WarnOnce(const std::string& id)
		{
			std::lock_guard l(g_stateLock);
			return g_warned.insert(id).second;
		}

		std::string Normalize(std::string p)
		{
			std::replace(p.begin(), p.end(), '/', '\\');
			p = Util::Trim(p);
			if (Util::IStartsWith(p, "data\\")) {
				p.erase(0, 5);
			}
			while (!p.empty() && p.front() == '\\') {
				p.erase(0, 1);
			}
			return p;
		}

		std::filesystem::path DiskPath(const std::string& rel)
		{
			std::string p = rel;
			std::replace(p.begin(), p.end(), '\\', '/');
			return std::filesystem::path("Data") / p;
		}

		void SaveIndex()
		{
			std::ostringstream out;
			out << "# " << kMarker << " - map of NBCPP SMP files to their original physics file\n";
			{
				std::lock_guard l(g_indexLock);
				for (auto& [gen, orig] : g_index) {
					out << gen << "|" << orig << "\n";
				}
			}
			std::string err;
			if (!Util::WriteTextAtomic(kSmpDir / "index.txt", out.str(), err)) {
				Log::Issue(Log::Code::E003_WriteFailed, "SMP index: " + err);
			}
		}

		void LoadIndex()
		{
			std::ifstream f(kSmpDir / "index.txt");
			std::string line;
			std::lock_guard l(g_indexLock);
			g_index.clear();
			while (std::getline(f, line)) {
				line = Util::Trim(line);
				if (line.empty() || line[0] == '#') {
					continue;
				}
				auto bar = line.find('|');
				if (bar != std::string::npos) {
					g_index[Util::Lower(line.substr(0, bar))] = line.substr(bar + 1);
				}
			}
		}

		// main thread
		RegionParams ParamsForActor(RE::Actor* a_actor)
		{
			RegionParams out;
			const auto& cfg = Config();
			if (!cfg.enabled || !cfg.smpEnabled) {
				return out;
			}
			std::map<std::string, std::string> sources;
			auto eff = EffectivePresets(a_actor, &sources);
			auto& store = Store::Get();
			std::lock_guard g(store.lock);
			auto& lib = PresetLibrary::Get();
			const ManagedNpc* npc = nullptr;
			if (auto it = store.npcs.find(Game::KeyFor(a_actor)); it != store.npcs.end()) {
				npc = &it->second;
			}
			for (auto& [region, presetName] : eff) {
				auto p = lib.Find(region, presetName);
				if (!p) {
					continue;
				}
				SmpTuning t = p->Smp();
				if (npc) {
					if (auto tw = npc->tweaks.find(region); tw != npc->tweaks.end()) {
						t.mult = Combine(t.mult, tw->second.smp);
					}
				}
				if (!t.IsNeutral()) {
					out[region] = std::move(t);
				}
			}
			Distribute::AdjustSmp(a_actor, sources, out);  // Quick distribute: low end / high end blend
			// 1.5: a separate SMP preset chosen for this NPC wins for its region
			if (npc) {
				for (auto& [region, presetName] : npc->smpPresets) {
					auto p = lib.Find(region, presetName);
					if (!p) {
						continue;
					}
					SmpTuning t = p->Smp();
					if (auto tw = npc->tweaks.find(region); tw != npc->tweaks.end()) {
						t.mult = Combine(t.mult, tw->second.smp);
					}
					if (t.IsNeutral()) {
						out.erase(region);
					} else {
						out[region] = std::move(t);
					}
				}
			}
			Shape::AdjustSmp(a_actor, out);  // shape mode: blend small/large presets by body size
			for (auto it = out.begin(); it != out.end();) {
				it = Yield::RegionYielded(it->first) ? out.erase(it) : std::next(it);  // 1.8: other physics mod
			}
			return out;
		}

		std::optional<std::string> Generate(const std::string& original, const RegionParams& params)
		{
			std::lock_guard l(g_genLock);
			std::string content;
			if (!Util::ReadText(DiskPath(original), content)) {
				if (WarnOnce("missing:" + Util::Lower(original))) {
					Log::Issue(Log::Code::E008_SMPFileMissing, original);
				}
				return std::nullopt;
			}
			std::string sig = original;
			for (auto& [region, p] : params) {
				sig += "|" + region + ":" + p.Signature();
			}
			sig += "|v2";
			const auto hash = Util::Fnv1a(sig + "#" + content);
			auto stem = Util::SafeName(DiskPath(original).stem().string());
			const auto fname = std::format("{}_{:016X}.xml", stem.empty() ? "physics" : stem, hash);
			const auto rel = kGeneratedPrefix + fname;
			const auto disk = kSmpDir / fname;

			std::error_code ec;
			if (!std::filesystem::exists(disk, ec)) {
				auto result = SmpXml::Adjust(content, MakeTuning(params));
				if (!result.error.empty()) {
					Log::Issue(Log::Code::E012_SMPXmlInvalid, original + ": " + result.error);
					return std::nullopt;
				}
				if (result.bones == 0 && result.constraints == 0) {
					Log::Debug(original + ": no bones of the chosen regions - left unchanged");
					return original;
				}
				if (result.skippedOther > 0 && WarnOnce("other:" + Util::Lower(original))) {
					Log::Issue(Log::Code::W106_SMPConstraintTypeSkipped, std::format("{}: {} stiffspring/conetwist constraint(s) left unchanged", original, result.skippedOther));
				}
				std::string err;
				if (!Util::WriteTextAtomic(disk, result.text, err)) {
					Log::Issue(Log::Code::E003_WriteFailed, err);
					return std::nullopt;
				}
				Log::Info(std::format("SMP: generated {} from {} ({} bones, {} constraints)", fname, original, result.bones, result.constraints));
			}
			{
				std::lock_guard il(g_indexLock);
				g_index[Util::Lower(rel)] = original;
			}
			SaveIndex();
			return rel;
		}

		std::vector<RE::TESObjectARMA*> CollectArmas(RE::Actor* a_actor)
		{
			std::set<RE::TESObjectARMA*> set;
			auto addArmo = [&](RE::TESObjectARMO* armo) {
				if (!armo) {
					return;
				}
				for (auto* aa : armo->armorAddons) {
					if (aa) {
						set.insert(aa);
					}
				}
			};
			auto inv = a_actor->GetInventory([](RE::TESBoundObject& o) { return o.IsArmor(); });
			for (auto& [obj, data] : inv) {
				const auto& [count, entry] = data;
				if (obj && count > 0 && entry && entry->IsWorn()) {
					addArmo(obj->As<RE::TESObjectARMO>());
				}
			}
			RE::TESObjectARMO* skin = nullptr;
			if (auto base = a_actor->GetActorBase()) {
				skin = base->skin;
			}
			if (!skin) {
				if (auto race = a_actor->GetRace()) {
					skin = race->skin;
				}
			}
			addArmo(skin);
			return { set.begin(), set.end() };
		}

		std::string OriginalOf(const std::string& current, bool& isOurs)
		{
			std::lock_guard l(g_indexLock);
			if (auto it = g_index.find(Util::Lower(current)); it != g_index.end()) {
				isOurs = true;
				return it->second;
			}
			isOurs = false;
			return current;
		}

		// keys whose physics file keeps being switched back by another mod -> NBCPP stops for them until the next load
		std::map<std::string, std::deque<std::chrono::steady_clock::time_point>> g_reloadTimes;
		std::set<std::string> g_blocked;

		bool AllowReload(const std::string& a_key)
		{
			std::lock_guard l(g_stateLock);
			if (g_blocked.count(a_key)) {
				return false;
			}
			auto now = std::chrono::steady_clock::now();
			auto& q = g_reloadTimes[a_key];
			q.push_back(now);
			while (!q.empty() && now - q.front() > std::chrono::seconds(60)) {
				q.pop_front();
			}
			if (q.size() > 6) {  // more than 6 reloads a minute: something keeps undoing it
				g_blocked.insert(a_key);
				return false;
			}
			return true;
		}

		void Reload(RE::FormID a_actorId, RE::FormID a_armaId, const std::string& a_key, const std::string& a_target, bool a_targetIsOurs)
		{
			if (!AllowReload(a_key)) {
				if (WarnOnce("pingpong:" + a_key)) {
					Log::Issue(Log::Code::W113_SmpPingPong, a_key + ": another mod keeps switching this NPC's SMP file back - NBCPP stops for this NPC until the next load (no fight)");
				}
				return;
			}
			RE::Actor* actor = RE::TESForm::LookupByID<RE::Actor>(a_actorId);
			RE::TESObjectARMA* arma = RE::TESForm::LookupByID<RE::TESObjectARMA>(a_armaId);
			if (!actor || !arma) {
				return;
			}
			auto args = RE::MakeFunctionArguments(std::move(actor), std::move(arma), RE::BSFixedString(a_target), false, Log::DebugEnabled());
			Papyrus::Call("DynamicHDT", "ReloadPhysicsFile", args, [a_actorId, a_key, a_target, a_targetIsOurs](const RE::BSScript::Variable& r) {
				const bool ok = r.IsBool() && r.GetBool();
				if (ok) {
					++g_applied;
					Perf::CountSmpSwap();
					Engine::Reapply(a_actorId, 1.0f);  // the new xml switched every bone on again
					if (Notify::Wants(Notify::Type::Reload, nullptr)) {
						Notify::SendGlobal(Notify::Type::Reload, std::format("NBCPP: SMP swap {}", a_key));
					}
					std::lock_guard l(g_stateLock);
					if (a_targetIsOurs) {
						g_overridden.insert(a_key);
					} else {
						g_overridden.erase(a_key);
					}
					Log::Debug(std::format("SMP: {} now uses {}", a_key, a_target));
				} else {
					++g_failed;
					Log::Issue(Log::Code::E009_SMPReloadFailed, std::format("{} -> {}", a_key, a_target));
				}
			});
		}

		// does this physics file move schlong bones? (cached per file; such files belong to Schlong Physics Swapper)
		std::mutex g_genBoneLock;
		std::map<std::string, bool> g_genBoneCache;
		bool FileMovesGenitals(const std::string& a_original)
		{
			const auto key = Util::Lower(a_original);
			{
				std::lock_guard l(g_genBoneLock);
				if (auto it = g_genBoneCache.find(key); it != g_genBoneCache.end()) {
					return it->second;
				}
			}
			bool yes = Util::IContains(a_original, "genital");
			if (!yes) {
				std::string text;
				if (Util::ReadText(DiskPath(a_original), text)) {
					const auto info = SmpXml::Read(text);
					std::vector<std::string> names;
					for (auto& d : info.dynamic) {
						names.push_back(d.name);
					}
					names.insert(names.end(), info.kinematic.begin(), info.kinematic.end());  // listed bones are bound by FSMP too
					for (auto& n : names) {
						auto r = Config().RegionForBone(n);
						if ((r && Util::IEquals(r->name, "Genitals")) || Util::IContains(n, "Genitals")) {
							yes = true;
							break;
						}
					}
				}
			}
			std::lock_guard l(g_genBoneLock);
			g_genBoneCache[key] = yes;
			return yes;
		}

		std::atomic<long long> g_lastStaleFix{ 0 };

		void HandleQueried(RE::FormID a_actorId, RE::FormID a_armaId, const std::string& a_key, const std::string& a_current, const RegionParams& a_params)
		{
			if (a_current.empty()) {
				return;
			}
			const auto current = Normalize(a_current);
			if (Util::IStartsWith(current, kLivePrefix)) {
				// SMP Lab live file: the Lab owns it while live tuning runs. A live file left behind after the Lab stopped
				// (e.g. Schlong Physics Swapper put it back on its next soft / erect switch) is restored here.
				if (!Lab::LiveActive() && a_key == "Player") {
					const auto now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
					if (now - g_lastStaleFix.load() > 30) {
						g_lastStaleFix = now;
						Log::Info("SMP: an SMP Editor test file was still on your character after the Lab stopped - putting the original back");
						Scheduler::Schedule("lab:stale", 1.0f, []() { Lab::StopLive(); });
					}
				}
				return;
			}
			bool currentIsOurs = false;
			const auto original = OriginalOf(current, currentIsOurs);
			if (!currentIsOurs && Util::IStartsWith(current, kGeneratedPrefix)) {
				Log::Issue(Log::Code::E012_SMPXmlInvalid, current + " is an NBCPP file missing from index.txt - cannot restore the original");
				return;
			}
			RegionParams params = a_params;
			if (Config().smpSkipGenitalsWithSPS && Env::SPSLoaded()) {  // false = "follow SPS": tune the file SPS / the mesh uses
				// SPS swaps the genital physics itself: never touch genital bones, in any file
				// a file that moves schlong bones is SPS's: reloading it hands those bones back to SMP while SPS has them on
				// CBPC (erect) - SPS then fights ("SMP resumed ownership") and the schlong barely moves. Never swap it.
				// only for characters that have a schlong (male / futa): SPS manages those
				bool hasSchlong = Futa::IsFuta(a_key);
				if (!hasSchlong) {
					if (auto a = RE::TESForm::LookupByID<RE::Actor>(a_actorId)) {
						auto base = a->GetActorBase();
						hasSchlong = base && base->GetSex() == RE::SEX::kMale;
					}
				}
				const bool genitalFile = hasSchlong && FileMovesGenitals(original);
				std::erase_if(params, [](const auto& kv) { return Util::IContains(kv.first, "genital"); });
				if (genitalFile) {
					params.clear();
				}
				if ((params.size() != a_params.size() || (genitalFile && !a_params.empty())) && WarnOnce("sps:" + Util::Lower(original))) {
					Log::Issue(Log::Code::W102_SPSGenitalsSkipped, original + (genitalFile ? ": moves schlong bones - NBCPP leaves this file to Schlong Physics Swapper (no SMP preset on it; [SMP] SkipGenitalsWhenSPS)" :
					                                                                          ": genital SMP is left to Schlong Physics Swapper ([SMP] SkipGenitalsWhenSPS)"));
				}
			}
			if (Scenes::PreNbcppFor(a_actorId)) {
				params.clear();  // OStim scene with pre-NBCPP physics: the original file
			}
			std::string target = original;
			if (!params.empty()) {
				// the settings / regions must not change while the xml is generated (Reload runs on the main thread)
				std::lock_guard g(Store::Get().lock);
				if (auto gen = Generate(original, params)) {
					target = *gen;
				}
			}
			if (Util::IEquals(target, current)) {
				return;
			}
			// ping-pong guard: another mod keeps putting its own file back -> stop fighting over this item for 10 minutes
			{
				using SC = std::chrono::steady_clock;
				static std::mutex lock;
				static std::map<std::pair<RE::FormID, RE::FormID>, std::deque<SC::time_point>> swaps;
				static std::map<std::pair<RE::FormID, RE::FormID>, SC::time_point> pausedUntil;
				std::lock_guard l(lock);
				const auto now = SC::now();
				const auto id = std::make_pair(a_actorId, a_armaId);
				if (auto p = pausedUntil.find(id); p != pausedUntil.end()) {
					if (now < p->second) {
						return;
					}
					pausedUntil.erase(p);
				}
				auto& q = swaps[id];
				q.push_back(now);
				while (!q.empty() && now - q.front() > std::chrono::seconds(60)) {
					q.pop_front();
				}
				if (q.size() > 3 && !Util::IEquals(target, original)) {
					// every swap reloads the physics (reset, short T-pose): 4 in a minute means another mod
					// (GT Softbody, SPS, an outfit script) keeps putting its file back
					pausedUntil[id] = now + std::chrono::minutes(10);
					q.clear();
					Log::Issue(Log::Code::W113_SmpPingPong, std::format("{}: {} keeps being switched back by another mod (4 times in a minute) - NBCPP stops swapping it for 10 minutes (no fight, no resets)", a_key, original));
					return;
				}
			}
			Reload(a_actorId, a_armaId, a_key, target, !Util::IEquals(target, original));
		}

		void ApplyActorNow(RE::Actor* a_actor)
		{
			if (!a_actor || !a_actor->Is3DLoaded()) {
				return;
			}
			const auto key = Game::KeyFor(a_actor);
			auto params = ParamsForActor(a_actor);
			bool had = false;
			{
				std::lock_guard l(g_stateLock);
				had = g_overridden.count(key) > 0;
			}
			if (params.empty() && !had) {
				return;
			}
			const auto actorId = a_actor->GetFormID();
			for (auto* arma : CollectArmas(a_actor)) {
				const auto armaId = arma->GetFormID();
				RE::Actor* act = a_actor;
				RE::TESObjectARMA* aa = arma;
				auto args = RE::MakeFunctionArguments(std::move(act), std::move(aa), Log::DebugEnabled());
				Papyrus::Call("DynamicHDT", "QueryCurrentPhysicsFile", args, [actorId, armaId, key, params](const RE::BSScript::Variable& r) {
					std::string current;
					if (r.IsString()) {
						current = std::string(r.GetString());
					}
					HandleQueried(actorId, armaId, key, current, params);
				});
			}
		}

		void RunJob(const std::string& a_key)
		{
			if (!Env::FSMPLoaded()) {
				return;  // (also runs with SMP disabled, to restore originals)
			}
			if (a_key != "*") {
				auto actor = Game::FindActor(a_key);
				if (actor && actor->Is3DLoaded()) {
					bool had = false;
					{
						std::lock_guard l(g_stateLock);
						had = g_overridden.count(a_key) > 0;
					}
					if (!had && !Perf::SmpAllowedFor(actor)) {
						return;  // Performance: followers only / radius / culled (restored characters are scheduled again)
					}
					if (!Scenes::SceneStateFresh(20.0f)) {
						Schedule(a_key, 1.5f);  // first ask OStim who is in a scene (missed events / settings changed)
						return;
					}
					if (Scenes::SceneBusy(actor->GetFormID()) && !(had && Scenes::PreNbcppFor(actor->GetFormID()))) {
						// during an OStim scene undressing fires equip events: reloading a body xml then resets the
						// physics (and flashes a T-pose). Wait until the scene ended and OStim redressed.
						// (pre-NBCPP physics: the one restore of the original files at the scene start is allowed)
						Schedule(a_key, 5.0f);
						return;
					}
					if (!Perf::TakeSmpToken()) {
						Schedule(a_key, 1.0f);  // over the SMP updates per second limit: later
						return;
					}
					ApplyActorNow(actor);
				}
				return;
			}
			if (!Scenes::SceneStateFresh(20.0f)) {
				Schedule("*", 1.5f);  // first ask OStim who is in a scene
				return;
			}
			// all loaded actors (rules may apply to anybody) + overridden ones
			std::set<RE::Actor*> actors;
			if (auto pc = RE::PlayerCharacter::GetSingleton()) {
				actors.insert(pc);
			}
			if (auto lists = RE::ProcessLists::GetSingleton()) {
				for (auto& h : lists->highActorHandles) {
					if (auto a = h.get().get()) {
						actors.insert(a);
					}
				}
			}
			{
				std::set<std::string> keys;
				{
					std::lock_guard l(g_stateLock);
					keys = g_overridden;
				}
				for (auto& k : keys) {
					if (auto a = Game::FindActor(k)) {
						actors.insert(a);
					}
				}
			}
			// nearest first (Performance: max characters, SMP updates per second)
			std::vector<std::pair<float, RE::Actor*>> sorted;
			auto player = RE::PlayerCharacter::GetSingleton();
			const auto ppos = player ? player->GetPosition() : RE::NiPoint3{};
			for (auto* a : actors) {
				if (a && a->Is3DLoaded()) {
					sorted.push_back({ a == player || !player ? 0.0f : ppos.GetDistance(a->GetPosition()), a });
				}
			}
			std::stable_sort(sorted.begin(), sorted.end(), [](auto& x, auto& y) { return x.first < y.first; });
			const auto perf = Perf::Get();
			int n = 0, later = 0, skipped = 0;
			for (auto& [d, a] : sorted) {
				bool had = false;
				{
					std::lock_guard l(g_stateLock);
					had = g_overridden.count(Game::KeyFor(a)) > 0;
				}
				if (Scenes::SceneBusy(a->GetFormID())) {
					Schedule(Game::KeyFor(a), 5.0f);  // after the OStim scene
					continue;
				}
				if (!had && (!Perf::SmpAllowedFor(a) || (perf.maxActors > 0 && n + later >= perf.maxActors))) {
					++skipped;  // restoring an NBCPP file always happens
					continue;
				}
				if (!Perf::TakeSmpToken()) {
					// spread the rest over the next seconds
					const float rate = static_cast<float>(std::max(perf.smpPerSecond, 1));
					Schedule(Game::KeyFor(a), 1.0f + static_cast<float>(later) / rate);
					++later;
					continue;
				}
				ApplyActorNow(a);
				++n;
			}
			SetStatus(std::format("SMP: checked {} loaded NPC(s){}{}", n, later ? std::format(", {} spread over the next seconds", later) : "", skipped ? std::format(", {} skipped (Performance)", skipped) : ""));
		}

		class EventSink :
			public RE::BSTEventSink<RE::TESObjectLoadedEvent>,
			public RE::BSTEventSink<RE::TESEquipEvent>
		{
		public:
			static EventSink* Get()
			{
				static EventSink sink;
				return &sink;
			}

			RE::BSEventNotifyControl ProcessEvent(const RE::TESObjectLoadedEvent* a_event, RE::BSTEventSource<RE::TESObjectLoadedEvent>*) override
			{
				NBCPP_TRY_BEGIN
				const auto& cfg = Config();
				if (a_event && a_event->loaded && cfg.enabled && cfg.smpEnabled && cfg.smpAutoApply && Available()) {
					if (auto actor = RE::TESForm::LookupByID<RE::Actor>(a_event->formID)) {
						SMP::Schedule(Game::KeyFor(actor), cfg.smpApplyDelaySeconds);
					}
				}
				NBCPP_TRY_END("SMP loaded event")
				return RE::BSEventNotifyControl::kContinue;
			}

			RE::BSEventNotifyControl ProcessEvent(const RE::TESEquipEvent* a_event, RE::BSTEventSource<RE::TESEquipEvent>*) override
			{
				NBCPP_TRY_BEGIN
				const auto& cfg = Config();
				if (a_event && a_event->actor && cfg.enabled && cfg.smpEnabled && cfg.smpAutoApply && Available()) {
					if (auto actor = a_event->actor->As<RE::Actor>()) {
						SMP::Schedule(Game::KeyFor(actor), 3.0f);
					}
				}
				NBCPP_TRY_END("SMP equip event")
				return RE::BSEventNotifyControl::kContinue;
			}
		};
	}

	bool Available()
	{
		return Config().smpEnabled && Env::FSMPLoaded();
	}

	void Init()
	{
		NBCPP_TRY_BEGIN
		LoadIndex();
		if (!g_eventsRegistered.exchange(true)) {
			if (auto holder = RE::ScriptEventSourceHolder::GetSingleton()) {
				holder->AddEventSink<RE::TESObjectLoadedEvent>(EventSink::Get());
				holder->AddEventSink<RE::TESEquipEvent>(EventSink::Get());
			}
		}
		if (Config().smpEnabled && !Env::FSMPLoaded()) {
			Log::Issue(Log::Code::E006_FSMPNotFound, "hdtSMP64.dll not loaded - SMP features disabled");
		} else if (Config().smpEnabled && !Env::ScriptExists("DynamicHDT")) {
			Log::Issue(Log::Code::W109_VersionOld, "DynamicHDT.pex not found - per-NPC SMP needs Faster HDT-SMP 2.x or newer with its scripts");
		}
		NBCPP_TRY_END("SMP::Init")
	}

	void Schedule(const std::string& a_key, float a_delaySeconds)
	{
		Scheduler::Schedule("smp:" + a_key, a_delaySeconds, [a_key]() { RunJob(a_key); });
	}

	void ScheduleAll(float a_delaySeconds)
	{
		Schedule("*", a_delaySeconds);
	}

	std::string ApplyAll()
	{
		if (!Env::FSMPLoaded()) {
			return "SMP: Faster HDT-SMP not found - skipped.";
		}
		ScheduleAll(0.1f);  // with SMP or NBCPP disabled this restores the original physics files
		if (!Config().smpEnabled || !Config().enabled) {
			return ActiveOverrides() > 0 ? "SMP: restoring original physics files." : "SMP: off.";
		}
		return "SMP: updating loaded NPCs.";
	}

	int ActiveOverrides()
	{
		std::lock_guard l(g_stateLock);
		return static_cast<int>(g_overridden.size());
	}

	std::string LastStatus()
	{
		std::lock_guard l(g_stateLock);
		return std::format("{} | reloads ok: {}, failed: {}", g_lastStatus, g_applied.load(), g_failed.load());
	}

	void QueryPhysicsFiles(RE::Actor* a_actor, std::function<void(std::vector<PhysicsFile>)> a_done)
	{
		if (!a_actor || !Env::FSMPLoaded()) {
			a_done({});
			return;
		}
		auto armas = CollectArmas(a_actor);
		struct Shared
		{
			std::mutex m;
			std::vector<PhysicsFile> files;
			int pending{ 0 };
			std::function<void(std::vector<PhysicsFile>)> done;
		};
		auto shared = std::make_shared<Shared>();
		shared->pending = static_cast<int>(armas.size());
		shared->done = std::move(a_done);
		if (armas.empty()) {
			shared->done({});
			return;
		}
		for (auto* arma : armas) {
			std::string name = arma->GetFormEditorID() && *arma->GetFormEditorID() ? arma->GetFormEditorID() : std::format("{:08X}", arma->GetFormID());
			const auto armaId = arma->GetFormID();
			RE::Actor* act = a_actor;
			RE::TESObjectARMA* aa = arma;
			auto finish = [shared, name, armaId](const std::string& file) {
				std::vector<PhysicsFile> result;
				bool last = false;
				{
					std::lock_guard l(shared->m);
					if (!file.empty()) {
						PhysicsFile pf;
						pf.armorAddon = name;
						pf.armaId = armaId;
						pf.file = Normalize(file);
						pf.original = OriginalOf(pf.file, pf.ours);
						shared->files.push_back(pf);
					}
					last = --shared->pending == 0;
					if (last) {
						result = shared->files;
					}
				}
				if (last) {
					shared->done(result);
				}
			};
			auto args = RE::MakeFunctionArguments(std::move(act), std::move(aa), false);
			if (!Papyrus::Call("DynamicHDT", "QueryCurrentPhysicsFile", args, [finish](const RE::BSScript::Variable& r) {
					finish(r.IsString() ? std::string(r.GetString()) : std::string{});
				})) {
				finish({});
			}
		}
	}

	void TogglePhysics(RE::Actor* a_actor, const std::vector<std::string>& a_bones, bool a_on, std::function<void(std::vector<bool>)> a_done)
	{
		if (!a_actor || a_bones.empty() || !Env::FSMPLoaded()) {
			a_done({});
			return;
		}
		std::vector<RE::BSFixedString> bones(a_bones.begin(), a_bones.end());
		RE::Actor* act = a_actor;
		auto args = RE::MakeFunctionArguments(std::move(act), std::move(bones), std::move(a_on));
		if (!Papyrus::Call("DynamicHDT", "TogglePhysics", args, [a_done](const RE::BSScript::Variable& r) {
				std::vector<bool> prev;
				RE::BSScript::Variable v = r;  // non-const copy (GetArray is not const in every CommonLib version)
				if (v.IsArray()) {
					if (auto arr = v.GetArray()) {
						for (std::uint32_t i = 0; i < arr->size(); ++i) {
							prev.push_back((*arr)[i].IsBool() && (*arr)[i].GetBool());
						}
					}
				}
				a_done(prev);
			})) {
			a_done({});
		}
	}

	std::string NormalizePath(const std::string& a_fsmpPath)
	{
		return Normalize(a_fsmpPath);
	}

	std::filesystem::path DiskPathFor(const std::string& a_fsmpPath)
	{
		bool ours = false;
		return DiskPath(OriginalOf(Normalize(a_fsmpPath), ours));
	}

	bool MovesGenitals(const std::string& a_fsmpPath)
	{
		bool ours = false;
		return FileMovesGenitals(OriginalOf(Normalize(a_fsmpPath), ours));
	}

	// ------------------------------------------------------------------ installed SMP files
	namespace
	{
		std::mutex g_scanLock;
		bool g_scanned{ false };
		std::vector<std::pair<std::string, std::vector<SmpXml::BoneInfo>>> g_files;  // relative name -> dynamic bones
		std::map<std::string, BoneBase> g_bones;
	}

	void ScanFiles()
	{
		std::lock_guard l(g_scanLock);
		g_files.clear();
		g_bones.clear();
		g_scanned = true;
		std::error_code ec;
		std::vector<std::filesystem::path> paths;
		for (std::filesystem::directory_iterator it(kHdtDir, ec), end; !ec && it != end; it.increment(ec)) {
			if (it->is_regular_file() && Util::IEquals(it->path().extension().string(), ".xml")) {
				paths.push_back(it->path());
			}
		}
		std::sort(paths.begin(), paths.end());
		for (auto& p : paths) {
			std::string text;
			if (!Util::ReadText(p, text) || text.size() > 4 * 1024 * 1024) {
				continue;
			}
			auto bones = SmpXml::Describe(text);
			if (bones.empty()) {
				continue;
			}
			const auto name = "hdtSkinnedMeshConfigs\\" + p.filename().string();
			for (auto& b : bones) {
				g_bones.try_emplace(b.name, BoneBase{ name, b.values });
			}
			g_files.emplace_back(name, std::move(bones));
		}
		Log::Debug(std::format("SMP scan: {} xml files with dynamic bones, {} bones", g_files.size(), g_bones.size()));
	}

	namespace
	{
		void EnsureScanned()
		{
			bool need = false;
			{
				std::lock_guard l(g_scanLock);
				need = !g_scanned;
			}
			if (need) {
				ScanFiles();
			}
		}
	}

	std::vector<std::string> RegionBones(const std::string& a_region)
	{
		EnsureScanned();
		std::lock_guard l(g_scanLock);
		std::vector<std::string> out;
		for (auto& [name, _] : g_bones) {
			if (auto r = Config().RegionForBone(name); r && Util::IEquals(r->name, a_region)) {
				out.push_back(name);
			}
		}
		return out;
	}

	std::optional<BoneBase> FindBone(const std::string& a_bone)
	{
		EnsureScanned();
		std::lock_guard l(g_scanLock);
		auto it = g_bones.find(a_bone);
		if (it == g_bones.end()) {
			return std::nullopt;
		}
		return it->second;
	}

	std::vector<std::string> FilesWithRegion(const std::string& a_region)
	{
		EnsureScanned();
		std::lock_guard l(g_scanLock);
		std::vector<std::string> out;
		for (auto& [file, bones] : g_files) {
			for (auto& b : bones) {
				if (auto r = Config().RegionForBone(b.name); r && Util::IEquals(r->name, a_region)) {
					out.push_back(file);
					break;
				}
			}
		}
		return out;
	}

	std::string ExportRegion(const std::string& a_region, const SmpTuning& a_tuning, const std::string& a_label)
	{
		const auto files = FilesWithRegion(a_region);
		if (files.empty()) {
			return "No SMP xml in SKSE\\Plugins\\hdtSkinnedMeshConfigs has bones of " + a_region + ".";
		}
		const auto dir = kExportDir / "SMP";
		std::map<std::string, SmpTuning> regions{ { a_region, a_tuning } };
		const auto tuning = MakeTuning(regions);
		int written = 0, failed = 0;
		std::string names;
		for (auto& f : files) {
			std::string text;
			const auto base = f.substr(f.find_last_of("\\/") + 1);  // "hdtSkinnedMeshConfigs\\X.xml" -> "X.xml"
			if (!Util::ReadText(kHdtDir / base, text)) {
				Log::Issue(Log::Code::E008_SMPFileMissing, f);
				++failed;
				continue;
			}
			auto r = SmpXml::Adjust(text, tuning);
			if (!r.error.empty()) {
				Log::Issue(Log::Code::E012_SMPXmlInvalid, f + ": " + r.error);
				++failed;
				continue;
			}
			const auto fileName = std::filesystem::path(base);
			const auto out = SmpXml::MarkCopy(r.text, std::format("{} - copy of {} with {} (copy it into your own mod to use it for everybody)", kMarker, f, a_label));
			std::string err;
			if (!Util::IsOursOrMissing(dir / fileName, kMarker) || !Util::WriteTextAtomic(dir / fileName, out, err)) {
				Log::Issue(Log::Code::E003_WriteFailed, (dir / fileName).string() + " " + err);
				++failed;
				continue;
			}
			++written;
			names += (names.empty() ? "" : ", ") + fileName.string();
			Backup::ArchiveExport(dir / fileName, "SMP");
		}
		auto msg = std::format("Exported {} file(s) to Data\\SKSE\\Plugins\\NBCPP\\Exports\\SMP (MO2: Overwrite): {}.", written, names);
		if (failed) {
			msg += std::format(" {} failed (see log).", failed);
		}
		msg += " Copy them into your own mod's SKSE\\Plugins\\hdtSkinnedMeshConfigs to use them for every NPC.";
		return msg;
	}

	void ClearBlocked()
	{
		std::lock_guard l(g_stateLock);
		g_blocked.clear();
		g_reloadTimes.clear();
	}
}
