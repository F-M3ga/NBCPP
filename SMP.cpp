#include "SMP.h"
#include "Config.h"
#include "Data.h"
#include "Game.h"
#include "Log.h"
#include "Papyrus.h"
#include "SmpXml.h"
#include "Util.h"

namespace NBCPP::SMP
{
	namespace
	{
		using RegionParams = std::map<std::string, SmpParams>;  // only non-neutral regions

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
			auto eff = EffectivePresets(a_actor);
			auto& store = Store::Get();
			std::lock_guard g(store.lock);
			auto& lib = PresetLibrary::Get();
			for (auto& [region, presetName] : eff) {
				if (auto p = lib.Find(region, presetName); p && !p->smp.IsNeutral()) {
					out[region] = p->smp;
				}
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
			const auto hash = Util::Fnv1a(sig + "#" + content);
			auto stem = Util::SafeName(DiskPath(original).stem().string());
			const auto fname = std::format("{}_{:016X}.xml", stem.empty() ? "physics" : stem, hash);
			const auto rel = kGeneratedPrefix + fname;
			const auto disk = kSmpDir / fname;

			std::error_code ec;
			if (!std::filesystem::exists(disk, ec)) {
				const auto& cfg = Config();
				auto result = SmpXml::Adjust(content, [&](const std::string& bone) -> const SmpParams* {
					auto region = cfg.RegionForBone(bone);
					if (!region) {
						return nullptr;
					}
					auto it = params.find(region->name);
					return it == params.end() ? nullptr : &it->second;
				});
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

		void Reload(RE::FormID a_actorId, RE::FormID a_armaId, const std::string& a_key, const std::string& a_target, bool a_targetIsOurs)
		{
			RE::Actor* actor = RE::TESForm::LookupByID<RE::Actor>(a_actorId);
			RE::TESObjectARMA* arma = RE::TESForm::LookupByID<RE::TESObjectARMA>(a_armaId);
			if (!actor || !arma) {
				return;
			}
			auto args = RE::MakeFunctionArguments(std::move(actor), std::move(arma), RE::BSFixedString(a_target), false, Log::DebugEnabled());
			Papyrus::Call("DynamicHDT", "ReloadPhysicsFile", args, [a_key, a_target, a_targetIsOurs](const RE::BSScript::Variable& r) {
				const bool ok = r.IsBool() && r.GetBool();
				if (ok) {
					++g_applied;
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

		void HandleQueried(RE::FormID a_actorId, RE::FormID a_armaId, const std::string& a_key, const std::string& a_current, const RegionParams& a_params)
		{
			if (a_current.empty()) {
				return;
			}
			const auto current = Normalize(a_current);
			bool currentIsOurs = false;
			const auto original = OriginalOf(current, currentIsOurs);
			if (!currentIsOurs && Util::IStartsWith(current, kGeneratedPrefix)) {
				Log::Issue(Log::Code::E012_SMPXmlInvalid, current + " is an NBCPP file missing from index.txt - cannot restore the original");
				return;
			}
			RegionParams params = a_params;
			if (Config().smpSkipGenitalsWithSPS && Env::SPSLoaded()) {
				// SPS swaps the genital physics itself: never touch genital bones, in any file
				const bool genitalFile = Util::IContains(original, "genital");
				std::erase_if(params, [](const auto& kv) { return Util::IContains(kv.first, "genital"); });
				if (genitalFile) {
					params.clear();
				}
				if (params.size() != a_params.size() && WarnOnce("sps:" + Util::Lower(original))) {
					Log::Issue(Log::Code::W102_SPSGenitalsSkipped, original + ": genital SMP is left to Schlong Physics Swapper ([SMP] SkipGenitalsWhenSPS)");
				}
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
					ApplyActorNow(actor);
				}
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
			int n = 0;
			for (auto* a : actors) {
				if (a && a->Is3DLoaded()) {
					ApplyActorNow(a);
					++n;
				}
			}
			SetStatus(std::format("SMP: checked {} loaded NPC(s)", n));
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
			RE::Actor* act = a_actor;
			RE::TESObjectARMA* aa = arma;
			auto finish = [shared, name](const std::string& file) {
				std::vector<PhysicsFile> result;
				bool last = false;
				{
					std::lock_guard l(shared->m);
					if (!file.empty()) {
						PhysicsFile pf;
						pf.armorAddon = name;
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

	std::filesystem::path DiskPathFor(const std::string& a_fsmpPath)
	{
		bool ours = false;
		return DiskPath(OriginalOf(Normalize(a_fsmpPath), ours));
	}
}
