#include "Engines.h"
#include "Integrations.h"
#include "Apply.h"
#include "Backup.h"
#include "CBPCApi.h"
#include "CbpcData.h"
#include "Config.h"
#include "Data.h"
#include "Game.h"
#include "Log.h"
#include "Notify.h"
#include "Papyrus.h"
#include "Perf.h"
#include "SMP.h"
#include "Util.h"

// ============================================================================ Futa
namespace NBCPP::Futa
{
	namespace
	{
		const std::filesystem::path kFutaIni = kRootDir / "Futa.ini";
		constexpr auto kSchlongNode = "NPC Genitals01 [Gen01]";

		std::mutex g_lock;
		std::set<std::string> g_keys;
		std::atomic<bool> g_used{ false };
		std::atomic<bool> g_registered{ false };

		void Save()
		{
			std::ostringstream o;
			o << "; " << kMarker << " - futa characters NBCPP found (female + schlong bones). Delete to detect again.\n[Futa]\n";
			{
				std::lock_guard l(g_lock);
				for (auto& k : g_keys) {
					if (!Store::IsRuntimeKey(k)) {
						o << k << " = true\n";
					}
				}
			}
			const auto text = o.str();
			std::string cur, err;
			if (Util::ReadText(kFutaIni, cur) && cur == text) {
				return;
			}
			if (!Util::IsOursOrMissing(kFutaIni, kMarker)) {
				Log::Issue(Log::Code::E002_FileNotOwned, "NBCPP/Futa.ini has no NBCPP marker - not overwritten");
			} else if (!Util::WriteTextAtomic(kFutaIni, text, err)) {
				Log::Issue(Log::Code::E003_WriteFailed, "Futa.ini: " + err);
			}
		}

		void Changed()
		{
			Scheduler::Schedule("futa:save", 2.0f, []() { Save(); });
			if (g_used) {
				Apply::Request(2.0f);  // rules / groups with a futa filter get the new list
			}
		}

		// main thread
		void Detect(RE::Actor* a_actor)
		{
			if (!a_actor || !a_actor->Is3DLoaded()) {
				return;
			}
			auto base = a_actor->GetActorBase();
			if (!base) {
				return;
			}
			const auto key = Game::KeyFor(a_actor);
			bool futa = false;
			if (base->GetSex() == RE::SEX::kFemale) {
				if (auto root = a_actor->Get3D()) {
					futa = root->GetObjectByName(RE::BSFixedString(kSchlongNode)) != nullptr;
				}
			}
			bool changed = false;
			{
				std::lock_guard l(g_lock);
				changed = futa ? g_keys.insert(key).second : g_keys.erase(key) > 0;
			}
			if (changed) {
				Log::Info(std::format("Futa: {} ({}) {}", Game::NameFor(a_actor), key, futa ? "found" : "no longer has schlong bones"));
				Changed();
			}
		}

		class LoadSink : public RE::BSTEventSink<RE::TESObjectLoadedEvent>
		{
		public:
			static LoadSink* Get()
			{
				static LoadSink s;
				return &s;
			}
			RE::BSEventNotifyControl ProcessEvent(const RE::TESObjectLoadedEvent* a_event, RE::BSTEventSource<RE::TESObjectLoadedEvent>*) override
			{
				if (!a_event || !a_event->loaded) {
					return RE::BSEventNotifyControl::kContinue;
				}
				const auto id = a_event->formID;
				// the skeleton (and SOS / TNG schlong) is attached a moment after loading
				Scheduler::Schedule(std::format("futa:{:08X}", id), 3.0f, [id]() {
					NBCPP_TRY_BEGIN
					Detect(RE::TESForm::LookupByID<RE::Actor>(id));
					NBCPP_TRY_END("Futa detect")
				});
				return RE::BSEventNotifyControl::kContinue;
			}
		};
	}

	std::string OnlyConditionFor(const std::vector<std::string>& a_keys)
	{
		std::string out;
		for (auto& k : a_keys) {
			out += (out.empty() ? "" : " OR ") + Store::ConditionFor(k);
		}
		return out.empty() ? std::string(kNeverCondition) : out;
	}

	std::string ExcludeConditionFor(const std::vector<std::string>& a_keys)
	{
		std::string out;
		for (auto& k : a_keys) {
			out = AndConditions(out, "NOT " + Store::ConditionFor(k));
		}
		return out;
	}

	void Init()
	{
		NBCPP_TRY_BEGIN
		bool opened = false;
		auto entries = Util::ParseIni(kFutaIni, &opened);
		{
			std::lock_guard l(g_lock);
			for (auto& e : entries) {
				if (Util::IEquals(e.section, "Futa") && Util::ParseBool(e.value, false)) {
					g_keys.insert(Util::Trim(e.key));
				}
			}
		}
		if (!g_registered.exchange(true)) {
			if (auto holder = RE::ScriptEventSourceHolder::GetSingleton()) {
				holder->AddEventSink<RE::TESObjectLoadedEvent>(LoadSink::Get());
			}
		}
		Log::Info(std::format("Futa: {} known character(s)", Count()));
		NBCPP_TRY_END("Futa::Init")
	}

	void OnGameLoaded()
	{
		{
			std::lock_guard l(g_lock);
			std::erase_if(g_keys, [](const std::string& k) { return Store::IsRuntimeKey(k); });
		}
		// the player gets no "loaded" event: check her skeleton a moment after loading
		Scheduler::Schedule("futa:player", 6.0f, []() {
			NBCPP_TRY_BEGIN
			Detect(RE::PlayerCharacter::GetSingleton());
			NBCPP_TRY_END("Futa player")
		});
	}

	bool IsFuta(const std::string& a_key)
	{
		std::lock_guard l(g_lock);
		return g_keys.count(a_key) > 0;
	}

	bool IsFuta(RE::Actor* a_actor)
	{
		Detect(a_actor);
		return a_actor && IsFuta(Game::KeyFor(a_actor));
	}

	std::vector<std::string> Keys()
	{
		std::lock_guard l(g_lock);
		return { g_keys.begin(), g_keys.end() };
	}

	int Count()
	{
		std::lock_guard l(g_lock);
		return static_cast<int>(g_keys.size());
	}

	std::string OnlyCondition()
	{
		return OnlyConditionFor(Keys());
	}

	std::string ExcludeCondition()
	{
		return ExcludeConditionFor(Keys());
	}

	void SetUsed(bool a_used)
	{
		g_used = a_used;
	}
}

// ============================================================================ Engine per region
namespace NBCPP::Engine
{
	namespace
	{
		const std::filesystem::path kEngineIni = kRootDir / "EngineOverrides.ini";
		const char* kModeKeys[kModeCount] = { "Auto", "CBPC", "SMP", "Off" };

		std::mutex g_lock;
		std::map<std::string, std::map<std::string, int>> g_map;  // key -> region -> mode (never Auto)
		// what NBCPP switched off per loaded character, to undo it exactly (main thread)
		struct Applied
		{
			std::set<std::string> stoppedNodes;
			std::set<std::string> offBones;
		};
		std::map<RE::FormID, Applied> g_applied;
		std::atomic<bool> g_registered{ false };

		std::vector<std::string> RegionNodes(const std::string& a_region)
		{
			std::set<std::string> nodes;
			auto& data = CbpcData::Get();
			for (auto& alias : data.AliasesForRegion(a_region)) {
				for (auto& n : data.NodesForAlias(alias)) {
					nodes.insert(n);
				}
			}
			return { nodes.begin(), nodes.end() };
		}

		void SaveNow()
		{
			std::string text;
			{
				std::lock_guard l(g_lock);
				text = ToIni(g_map);
			}
			std::string err;
			if (!Util::IsOursOrMissing(kEngineIni, kUserMarker)) {
				Log::Issue(Log::Code::E002_FileNotOwned, "NBCPP/EngineOverrides.ini has no NBCPP marker - not overwritten");
			} else if (!Util::WriteTextAtomic(kEngineIni, text, err)) {
				Log::Issue(Log::Code::E003_WriteFailed, "EngineOverrides.ini: " + err);
			} else {
				Backup::Request(Backup::Trigger::Settings, "engine per region");
			}
		}

		// main thread: brings the character to exactly the wanted state
		void ApplyActor(RE::Actor* a_actor)
		{
			if (!a_actor || !a_actor->Is3DLoaded()) {
				return;
			}
			const auto id = a_actor->GetFormID();
			if (Perf::IsCulled(id)) {
				return;  // culling holds everything off; it calls Reapply when it switches back on
			}
			std::map<std::string, int> modes;
			if (Config().enabled && !Scenes::PreNbcppFor(id)) {  // pre-NBCPP physics in an OStim scene: all Auto
				std::lock_guard l(g_lock);
				if (auto it = g_map.find(Game::KeyFor(a_actor)); it != g_map.end()) {
					modes = it->second;
				}
			}
			std::set<std::string> wantNodesOff, wantBonesOff;
			for (auto& [region, mode] : modes) {
				if (!Blocked(region).empty()) {
					continue;
				}
				if (mode == kSmpOnly || mode == kOff) {
					for (auto& n : RegionNodes(region)) {
						wantNodesOff.insert(n);
					}
				}
				if (mode == kCbpcOnly || mode == kOff) {
					for (auto& b : SMP::RegionBones(region)) {
						wantBonesOff.insert(b);
					}
				}
			}
			auto& done = g_applied[id];
			auto cbpc = CBPC::GetInterface();
			if (cbpc) {
				for (auto& n : done.stoppedNodes) {
					if (!wantNodesOff.count(n)) {
						cbpc->StartPhysics(a_actor, n.c_str());
					}
				}
				for (auto& n : wantNodesOff) {
					cbpc->StopPhysics(a_actor, n.c_str());  // also again after the game rebuilt the physics
				}
			}
			if (SMP::Available()) {
				std::vector<std::string> on, off(wantBonesOff.begin(), wantBonesOff.end());
				for (auto& b : done.offBones) {
					if (!wantBonesOff.count(b)) {
						on.push_back(b);
					}
				}
				if (!on.empty()) {
					SMP::TogglePhysics(a_actor, on, true, [](std::vector<bool>) {});
				}
				if (!off.empty()) {
					SMP::TogglePhysics(a_actor, off, false, [](std::vector<bool>) {});
				}
			}
			done.stoppedNodes = cbpc ? wantNodesOff : std::set<std::string>{};
			done.offBones = SMP::Available() ? wantBonesOff : std::set<std::string>{};
			if (done.stoppedNodes.empty() && done.offBones.empty()) {
				g_applied.erase(id);
			}
		}

		class LoadSink : public RE::BSTEventSink<RE::TESObjectLoadedEvent>
		{
		public:
			static LoadSink* Get()
			{
				static LoadSink s;
				return &s;
			}
			RE::BSEventNotifyControl ProcessEvent(const RE::TESObjectLoadedEvent* a_event, RE::BSTEventSource<RE::TESObjectLoadedEvent>*) override
			{
				if (!a_event || !a_event->loaded || Count() == 0) {
					return RE::BSEventNotifyControl::kContinue;
				}
				Reapply(a_event->formID, 4.0f);  // after the SMP / CBPC setup of the new 3D
				return RE::BSEventNotifyControl::kContinue;
			}
		};
	}

	const char* ModeName(int a_mode)
	{
		static const char* names[kModeCount] = { "Auto", "CBPC only", "SMP only", "Off" };
		return a_mode >= 0 && a_mode < kModeCount ? names[a_mode] : "?";
	}

	const char* ModeHelp(int a_mode)
	{
		switch (a_mode) {
		case kAuto: return "As your body / xml set it up (NBCPP does not switch anything).";
		case kCbpcOnly: return "SMP bones of this region are switched off, CBPC moves it.";
		case kSmpOnly: return "CBPC stops this region, SMP moves it. Needs SMP bones for this region in the worn xml (see Current).";
		case kOff: return "No physics for this region on this character (CBPC and SMP off).";
		default: return "";
		}
	}

	std::string ToIni(const std::map<std::string, std::map<std::string, int>>& a_map)
	{
		std::ostringstream o;
		o << "; " << kUserMarker << " - NBCPP engine per region (Assign NPC Preset Directly tab). Survives updates.\n[Engines]\n";
		for (auto& [key, regions] : a_map) {
			std::string line;
			for (auto& [region, mode] : regions) {
				if (mode > kAuto && mode < kModeCount) {
					line += std::format("{}{}:{}", line.empty() ? "" : ", ", region, kModeKeys[mode]);
				}
			}
			if (!line.empty()) {
				o << key << " = " << line << "\n";
			}
		}
		return o.str();
	}

	std::map<std::string, std::map<std::string, int>> FromIniText(const std::string& a_text)
	{
		std::map<std::string, std::map<std::string, int>> out;
		std::istringstream in(a_text);
		std::string line, section;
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
			const auto eq = t.find(" = ");  // keys contain '|' and may contain '='-free plugin names
			if (!Util::IEquals(section, "Engines") || eq == std::string::npos) {
				continue;
			}
			const auto key = Util::Trim(t.substr(0, eq));
			for (auto& item : Util::SplitList(t.substr(eq + 3))) {
				const auto colon = item.rfind(':');
				if (colon == std::string::npos) {
					continue;
				}
				const auto region = Util::SafeName(Util::Trim(item.substr(0, colon)));
				const auto mode = Util::Trim(item.substr(colon + 1));
				for (int m = kCbpcOnly; m < kModeCount; ++m) {
					if (Util::IEquals(mode, kModeKeys[m]) && !region.empty() && !key.empty()) {
						out[key][region] = m;
					}
				}
			}
		}
		return out;
	}

	void Init()
	{
		NBCPP_TRY_BEGIN
		std::string text;
		if (Util::ReadText(kEngineIni, text)) {
			auto m = FromIniText(text);
			std::lock_guard l(g_lock);
			g_map = std::move(m);
		}
		if (!g_registered.exchange(true)) {
			if (auto holder = RE::ScriptEventSourceHolder::GetSingleton()) {
				holder->AddEventSink<RE::TESObjectLoadedEvent>(LoadSink::Get());
			}
		}
		NBCPP_TRY_END("Engine::Init")
	}

	void OnGameLoaded()
	{
		g_applied.clear();  // the game rebuilt everything
		{
			std::lock_guard l(g_lock);
			std::erase_if(g_map, [](auto& kv) { return Store::IsRuntimeKey(kv.first); });
		}
		if (auto player = RE::PlayerCharacter::GetSingleton()) {
			Reapply(player->GetFormID(), 5.0f);
		}
	}

	int Get(const std::string& a_key, const std::string& a_region)
	{
		std::lock_guard l(g_lock);
		auto it = g_map.find(a_key);
		if (it == g_map.end()) {
			return kAuto;
		}
		auto r = it->second.find(a_region);
		return r == it->second.end() ? kAuto : r->second;
	}

	std::map<std::string, int> For(const std::string& a_key)
	{
		std::lock_guard l(g_lock);
		auto it = g_map.find(a_key);
		return it == g_map.end() ? std::map<std::string, int>{} : it->second;
	}

	int Count()
	{
		std::lock_guard l(g_lock);
		return static_cast<int>(g_map.size());
	}

	std::string Blocked(const std::string& a_region)
	{
		if (Util::IEquals(a_region, "Genitals") && Env::SPSLoaded()) {
			return "Schlong Physics Swapper switches the schlong between CBPC and SMP itself - NBCPP does not interfere.";
		}
		return {};
	}

	std::string Set(const std::string& a_key, const std::string& a_region, int a_mode)
	{
		if (auto b = Blocked(a_region); !b.empty()) {
			return b;
		}
		a_mode = std::clamp(a_mode, 0, kModeCount - 1);
		{
			std::lock_guard l(g_lock);
			if (a_mode == kAuto) {
				if (auto it = g_map.find(a_key); it != g_map.end()) {
					it->second.erase(a_region);
					if (it->second.empty()) {
						g_map.erase(it);
					}
				}
			} else {
				g_map[a_key][a_region] = a_mode;
			}
		}
		Scheduler::Schedule("engine:save", 1.0f, []() { SaveNow(); });
		Scheduler::Schedule("engine:set:" + a_key, 0.0f, [a_key]() {
			NBCPP_TRY_BEGIN
			auto actor = Game::FindActor(a_key);
			ApplyActor(actor);
			NBCPP_TRY_END("Engine::Set")
		});
		return std::format("{}: {}", a_region, ModeName(a_mode));
	}

	void ReapplyAll()
	{
		std::set<RE::FormID> ids;
		for (auto& [id, a] : g_applied) {
			ids.insert(id);
		}
		{
			std::lock_guard l(g_lock);
			for (auto& [key, m] : g_map) {
				if (auto a = Game::FindActor(key)) {
					ids.insert(a->GetFormID());
				}
			}
		}
		for (auto id : ids) {
			Reapply(id, 0.2f);
		}
	}

	void Reapply(RE::FormID a_id, float a_delay)
	{
		Scheduler::Schedule(std::format("engine:{:08X}", a_id), a_delay, [a_id]() {
			NBCPP_TRY_BEGIN
			auto actor = RE::TESForm::LookupByID<RE::Actor>(a_id);
			if (!actor) {
				return;
			}
			bool any = false;
			{
				std::lock_guard l(g_lock);
				any = g_map.count(Game::KeyFor(actor)) > 0;
			}
			if (any || g_applied.count(a_id)) {
				ApplyActor(actor);
			}
			NBCPP_TRY_END("Engine::Reapply")
		});
	}
}
