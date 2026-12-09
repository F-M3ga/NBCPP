#include "Notify.h"
#include "Integrations.h"
#include "Apply.h"
#include "CbpcData.h"
#include "Config.h"
#include "Data.h"
#include "Engines.h"
#include "Game.h"
#include "Log.h"
#include "Papyrus.h"
#include "Presets.h"
#include "Reset.h"
#include "Resolve.h"
#include "SMP.h"
#include "Shape.h"
#include "Util.h"

namespace NBCPP
{
	bool GT::PluginActive(std::string_view a_name, std::string* a_how)
	{
		auto dh = RE::TESDataHandler::GetSingleton();
		if (!dh) {
			if (a_how) *a_how = "game data not ready";
			return false;
		}
		if (dh->LookupLoadedModByName(a_name)) {
			if (a_how) *a_how = "loaded";
			return true;
		}
		if (dh->LookupLoadedLightModByName(a_name)) {
			if (a_how) *a_how = "loaded (light)";
			return true;
		}
		// fallback: walk every plugin file the game knows; 0xFF = in Data but not active
		for (auto* file : dh->files) {
			if (file && Util::IEquals(std::string(file->GetFilename()), std::string(a_name))) {
				const bool on = file->GetCompileIndex() != 0xFF;
				if (a_how) *a_how = on ? "loaded (file list)" : "in Data but not active";
				return on;
			}
		}
		if (a_how) *a_how = "not in load order";
		return false;
	}

	namespace
	{
		const std::filesystem::path kIni = kRootDir / "Integrations.ini";
		std::mutex g_lock;
		GT::Settings g_gt;
		Scenes::Settings g_sc;

		std::string Bool(bool b) { return b ? "true" : "false"; }

		const char* ModeName(Scenes::Mode m)
		{
			switch (m) {
			case Scenes::Mode::SwitchToSmp:
				return "SMP";
			case Scenes::Mode::Nothing:
				return "Nothing";
			default:
				return "CBPC";
			}
		}

		void SaveNow()
		{
			std::ostringstream o;
			{
				std::lock_guard l(g_lock);
				o << "; " << kUserMarker << " - NBCPP integrations (GT Softbody, OStim). Survives updates.\n";
				o << "[GT]\nEnabled = " << Bool(g_gt.enabled) << "\nApplyPresets = " << Bool(g_gt.applyPresets) << "\nUltraPlayerKey = " << g_gt.ultraPlayerKey << "\nUltraTargetKey = " << g_gt.ultraTargetKey
				  << "\nResetPhysicsKey = " << g_gt.resetKey << "\n\n[GT.Presets]\n; player / NPC key / race:EditorID = GT xml file in meshes\\actors\\character\\character assets\n";
				for (auto& [k, v] : g_gt.presets) {
					o << k << " = " << v << "\n";
				}
				o << "\n[GT.Ultra]\n; characters with the GT Ultra body (player or Plugin.esp|0xFormID of a unique NPC)\n";
				for (auto& k : g_gt.ultra) {
					o << k << " = on\n";
				}
				o << "\n[Scenes]\nEnabled = " << Bool(g_sc.enabled) << "\nMode = " << ModeName(g_sc.mode) << "\nPlayerScenesOnly = " << Bool(g_sc.playerScenesOnly)
				  << "\nUltra = " << Bool(g_sc.ultra) << "\n; IgnoreNBCPP = true: NBCPP changes nothing for characters in an OStim scene (no swaps, no CBPC reloads until it ends)"
				  << "\nIgnoreNBCPP = " << Bool(g_sc.ignoreNbcpp) << "\n; PreNBCPPPhysics = true (with IgnoreNBCPP): their physics as without NBCPP during the scene (one reload at the start and the end)"
				  << "\nPreNBCPPPhysics = " << Bool(g_sc.preNbcpp) << "\n\n[Scenes.Presets]\n; region = preset used during scenes (Mode = CBPC)\n";
				for (auto& [r, p] : g_sc.presets) {
					o << r << " = " << p << "\n";
				}
			}
			std::string err;
			if (Util::IsOursOrMissing(kIni, kUserMarker) && !Util::WriteTextAtomic(kIni, o.str(), err)) {
				Log::Issue(Log::Code::E003_WriteFailed, "Integrations.ini: " + err);
			}
		}

		void SaveSoon()
		{
			Scheduler::Schedule("integrations:save", 1.0f, []() { SaveNow(); });
		}

		void Load()
		{
			bool opened = false;
			auto entries = Util::ParseIni(kIni, &opened);
			std::lock_guard l(g_lock);
			g_gt = {};
			g_sc = {};
			if (!opened) {
				return;
			}
			auto key = [](const std::string& v) {
				float x{};
				return Util::ParseFloat(Util::Trim(v), x) && x >= 0.0f && x < 512.0f ? static_cast<std::uint32_t>(x) : 0u;
			};
			for (auto& e : entries) {
				const auto& k = e.key;
				const auto v = Util::Trim(e.value);
				if (Util::IEquals(e.section, "GT")) {
					if (Util::IEquals(k, "Enabled")) g_gt.enabled = Util::ParseBool(v, true);
					else if (Util::IEquals(k, "ApplyPresets")) g_gt.applyPresets = Util::ParseBool(v, true);
					else if (Util::IEquals(k, "UltraPlayerKey")) g_gt.ultraPlayerKey = key(v);
					else if (Util::IEquals(k, "UltraTargetKey")) g_gt.ultraTargetKey = key(v);
					else if (Util::IEquals(k, "ResetPhysicsKey")) g_gt.resetKey = key(v);
				} else if (Util::IEquals(e.section, "GT.Presets")) {
					if (!v.empty() && v.find_first_of("\\/:") == std::string::npos && Util::IEquals(std::filesystem::path(v).extension().string(), ".xml")) {
						g_gt.presets[Util::Trim(k)] = v;
					}
				} else if (Util::IEquals(e.section, "GT.Ultra")) {
					if (Util::ParseBool(v, false)) {
						g_gt.ultra.insert(Util::Trim(k));
					}
				} else if (Util::IEquals(e.section, "Scenes")) {
					if (Util::IEquals(k, "Enabled")) g_sc.enabled = Util::ParseBool(v, false);
					else if (Util::IEquals(k, "Mode")) g_sc.mode = Util::IEquals(v, "SMP") ? Scenes::Mode::SwitchToSmp : Util::IEquals(v, "Nothing") ? Scenes::Mode::Nothing : Scenes::Mode::KeepCbpc;
					else if (Util::IEquals(k, "PlayerScenesOnly")) g_sc.playerScenesOnly = Util::ParseBool(v, false);
					else if (Util::IEquals(k, "Ultra")) g_sc.ultra = Util::ParseBool(v, false);
					else if (Util::IEquals(k, "IgnoreNBCPP")) g_sc.ignoreNbcpp = Util::ParseBool(v, false);
					else if (Util::IEquals(k, "PreNBCPPPhysics")) g_sc.preNbcpp = Util::ParseBool(v, false);
				} else if (Util::IEquals(e.section, "Scenes.Presets")) {
					if (!v.empty()) {
						g_sc.presets[Util::Trim(k)] = v;
					}
				}
			}
		}

		bool ModActive(const char* a_name)
		{
			return GT::PluginActive(a_name);
		}

		void Reload(RE::Actor* a_actor, RE::FormID a_arma, const std::string& a_path, std::function<void(bool)> a_done)
		{
			RE::Actor* actor = a_actor;
			RE::TESObjectARMA* arma = RE::TESForm::LookupByID<RE::TESObjectARMA>(a_arma);
			if (!actor || !arma) {
				a_done(false);
				return;
			}
			auto args = RE::MakeFunctionArguments(std::move(actor), std::move(arma), RE::BSFixedString(a_path), false, Log::DebugEnabled());
			if (!Papyrus::Call("DynamicHDT", "ReloadPhysicsFile", args, [a_done](const RE::BSScript::Variable& r) { a_done(r.IsBool() && r.GetBool()); })) {
				a_done(false);
			}
		}

		void CallCbpc(RE::Actor* a_actor, const std::string& a_profile, int a_percent)
		{
			RE::Actor* act = a_actor;
			auto args = RE::MakeFunctionArguments(std::move(act), RE::BSFixedString(a_profile), static_cast<std::int32_t>(a_percent));
			Papyrus::Call("CBPCPluginScript", "ApplyBounceInterpolation", args, [](const RE::BSScript::Variable&) {});
		}

		void RefreshCbpc(RE::Actor* a_actor)
		{
			RE::Actor* act = a_actor;
			auto args = RE::MakeFunctionArguments(std::move(act));
			Papyrus::Call("CBPCPluginScript", "RefreshActorBounceSettings", args, [](const RE::BSScript::Variable&) {});
		}

		bool HasNode(RE::Actor* a_actor, const char* a_node)
		{
			auto root = a_actor ? a_actor->Get3D(false) : nullptr;
			return root && root->GetObjectByName(RE::BSFixedString(a_node)) != nullptr;
		}

		bool IsFemale(RE::Actor* a_actor)
		{
			auto base = a_actor ? a_actor->GetActorBase() : nullptr;
			return base && base->GetSex() == RE::SEX::kFemale;
		}
	}

	// ======================================================================== GT
	namespace GT
	{
		namespace
		{
			std::mutex g_statusLock;
			std::string g_status = "-";
			std::atomic<int> g_weightMode{ -1 };

			struct UltraEntry
			{
				RE::TESObjectARMO* original{ nullptr };   // nullptr = the base had no own skin (race skin)
				RE::TESObjectARMO* composite{ nullptr };
			};
			std::map<RE::FormID, UltraEntry> g_ultra;  // NPC base -> skins
			std::recursive_mutex g_ultraLock;           // UI thread reads, main thread writes

			void SetStatus(const std::string& s)
			{
				{
					std::lock_guard l(g_statusLock);
					g_status = s;
				}
				Log::Info("GT: " + s);
			}

			std::string BaseKey(RE::TESNPC* a_base)
			{
				auto player = RE::PlayerCharacter::GetSingleton();
				if (player && player->GetActorBase() == a_base) {
					return "player";
				}
				auto file = a_base ? a_base->GetFile(0) : nullptr;
				if (!file) {
					return {};
				}
				return std::format("{}|0x{:X}", file->GetFilename(), a_base->GetLocalFormID());
			}

			RE::TESNPC* BaseFromKey(const std::string& a_key)
			{
				if (Util::IEquals(a_key, "player")) {
					auto p = RE::PlayerCharacter::GetSingleton();
					return p ? p->GetActorBase() : nullptr;
				}
				auto bar = a_key.find('|');
				auto dh = RE::TESDataHandler::GetSingleton();
				if (bar == std::string::npos || !dh) {
					return nullptr;
				}
				const auto id = static_cast<RE::FormID>(std::strtoul(a_key.substr(bar + 1).c_str(), nullptr, 16));
				return dh->LookupForm<RE::TESNPC>(id, a_key.substr(0, bar));
			}

			void Refresh3D(RE::TESNPC* a_base)
			{
				auto player = RE::PlayerCharacter::GetSingleton();
				if (player && player->GetActorBase() == a_base) {
					player->Update3DModel();
					return;
				}
				if (auto lists = RE::ProcessLists::GetSingleton()) {
					for (auto& h : lists->highActorHandles) {
						auto a = h.get().get();
						if (a && a->GetActorBase() == a_base) {
							a->Update3DModel();
						}
					}
				}
			}

			RE::TESObjectARMO* UltraSkin()
			{
				auto dh = RE::TESDataHandler::GetSingleton();
				return dh ? dh->LookupForm<RE::TESObjectARMO>(0x81A, kPlugin) : nullptr;
			}

			std::string ApplyUltraToBase(RE::TESNPC* a_base, bool a_on)
			{
				std::lock_guard ul(g_ultraLock);
				if (!a_base) {
					return "no character";
				}
				const auto id = a_base->GetFormID();
				if (!a_on) {
					auto it = g_ultra.find(id);
					if (it == g_ultra.end()) {
						return "Ultra was not on";
					}
					a_base->skin = it->second.original;
					g_ultra.erase(it);
					Refresh3D(a_base);
					return "Ultra off - normal GT body back";
				}
				if (auto it = g_ultra.find(id); it != g_ultra.end() && a_base->skin == it->second.composite) {
					return "Ultra is already on";
				}
				auto ultra = UltraSkin();
				auto orig = a_base->skin;
				RE::TESObjectARMO* source = orig;
				if (!source && a_base->race) {
					source = a_base->race->skin;
				}
				if (!ultra || !source) {
					return "no skin to change";
				}
				int body = 0;
				for (auto* aa : ultra->armorAddons) {
					if (aa && aa->HasPartOf(RE::BGSBipedObjectForm::BipedObjectSlot::kBody)) {
						++body;
					}
				}
				if (body == 0) {
					return "GT Ultra skin has no body part";
				}
				auto factory = RE::IFormFactory::GetConcreteFormFactoryByType<RE::TESObjectARMO>();
				RE::TESObjectARMO* composite = factory ? static_cast<RE::TESObjectARMO*>(factory->Create()) : nullptr;
				if (!composite) {
					return "cannot create the Ultra skin";
				}
				composite->bipedModelData = source->bipedModelData;
				composite->race = source->race;
				for (auto* aa : source->armorAddons) {
					if (aa && !aa->HasPartOf(RE::BGSBipedObjectForm::BipedObjectSlot::kBody)) {
						composite->armorAddons.push_back(aa);  // keep hands, feet, head parts of the original skin
					}
				}
				for (auto* aa : ultra->armorAddons) {
					if (aa && aa->HasPartOf(RE::BGSBipedObjectForm::BipedObjectSlot::kBody)) {
						composite->armorAddons.push_back(aa);
					}
				}
				g_ultra[id] = { orig, composite };
				a_base->skin = composite;
				Refresh3D(a_base);
				return "Ultra on";
			}
		}

		Settings Get()
		{
			std::lock_guard l(g_lock);
			return g_gt;
		}

		void Set(const Settings& a_settings)
		{
			bool was;
			{
				std::lock_guard l(g_lock);
				was = g_gt.enabled;
				g_gt = a_settings;
			}
			SaveSoon();
			if (was != a_settings.enabled) {
				// GT tools off: give every Ultra character its own skin back (the list is kept for when you switch on again)
				Scheduler::Schedule("gt:toggle", 0.0f, [on = a_settings.enabled]() {
					NBCPP_TRY_BEGIN
					std::lock_guard ul(g_ultraLock);
					for (auto& k : Get().ultra) {
						if (auto base = BaseFromKey(k)) {
							ApplyUltraToBase(base, on && UltraProblem().empty());
						}
					}
					Log::Info(on ? "GT tools on" : "GT tools off - Ultra characters have their own skin back");
					NBCPP_TRY_END("GT toggle")
				});
			}
		}

		bool Installed()
		{
			return ModActive(kPlugin);
		}

		// The skin decides it too: with clothes on the "Softbody" node is not there yet
		bool SkinIsGT(RE::Actor* a_actor)
		{
			auto base = a_actor ? a_actor->GetActorBase() : nullptr;
			if (!base) {
				return false;
			}
			auto skin = base->skin ? base->skin : (base->race ? base->race->skin : nullptr);
			if (!skin) {
				return false;
			}
			for (auto arma : skin->armorAddons) {
				if (!arma) {
					continue;
				}
				for (int i = 0; i < 2; ++i) {
					const char* m = arma->bipedModels[i].GetModel();
					if (m && Util::Lower(m).find("softbody") != std::string::npos) {
						return true;
					}
				}
			}
			return false;
		}

		bool IsGTBody(RE::Actor* a_actor)
		{
			return HasNode(a_actor, "Softbody") || HasNode(a_actor, "GTC") || SkinIsGT(a_actor);
		}

		bool IsUltraBody(RE::Actor* a_actor)
		{
			return HasNode(a_actor, "GTC");
		}

		std::vector<std::string> PresetFiles()
		{
			std::vector<std::string> out;
			std::error_code ec;
			const auto dir = std::filesystem::path("Data") / "meshes" / "actors" / "character" / "character assets";
			for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
				const auto name = it->path().filename().string();
				const auto l = Util::Lower(name);
				if (it->is_regular_file() && l.starts_with("softbody") && l.ends_with(".xml")) {
					out.push_back(name);
				}
			}
			std::sort(out.begin(), out.end());
			return out;
		}

		std::string PresetFor(RE::Actor* a_actor, std::string* a_source)
		{
			if (!a_actor) {
				return {};
			}
			const auto s = Get();
			auto find = [&](const std::string& k) -> std::string {
				for (auto& [key, file] : s.presets) {
					if (Util::IEquals(key, k)) {
						if (a_source) {
							*a_source = key;
						}
						return file;
					}
				}
				return {};
			};
			if (auto f = find(Game::KeyFor(a_actor)); !f.empty()) {
				return f;
			}
			if (a_actor->IsPlayerRef()) {
				if (auto f = find("player"); !f.empty()) {
					return f;
				}
			}
			if (auto race = a_actor->GetRace()) {
				const char* ed = race->GetFormEditorID();
				if (ed && *ed) {
					if (auto f = find(std::string("race:") + ed); !f.empty()) {
						return f;
					}
				}
				if (auto f = find(std::format("race:{:08X}", race->GetFormID())); !f.empty()) {
					return f;
				}
			}
			return {};
		}

		void ApplyPreset(RE::Actor* a_actor)
		{
			const auto s = Get();
			if (!a_actor || !s.enabled || !s.applyPresets || !Installed() || !Env::FSMPLoaded() || !IsGTBody(a_actor)) {
				return;
			}
			const auto want = PresetFor(a_actor);
			if (want.empty()) {
				return;
			}
			if (Scenes::SceneBusy(a_actor->GetFormID())) {
				// a GT preset is an SMP reload (reset / T-pose flash): after the OStim scene
				const auto sid = a_actor->GetFormID();
				Scheduler::Schedule(std::format("gt:after:{:08X}", sid), 10.0f, [sid]() {
					if (auto a = RE::TESForm::LookupByID<RE::Actor>(sid)) {
						ApplyPreset(a);
					}
				});
				return;
			}
			auto dh = RE::TESDataHandler::GetSingleton();
			if (auto exclude = dh ? dh->LookupForm<RE::SpellItem>(0x838, kPlugin) : nullptr; exclude && a_actor->HasSpell(exclude)) {
				return;  // GT's own "exclude" spell
			}
			const auto id = a_actor->GetFormID();
			const auto key = Game::KeyFor(a_actor);
			const auto wantPath = std::string(kFolder) + want;
			SMP::QueryPhysicsFiles(a_actor, [id, key, wantPath, want](std::vector<SMP::PhysicsFile> files) {
				for (auto& f : files) {
					const auto orig = Util::Lower(f.original.empty() ? f.file : f.original);
					if (orig.find("character assets\\softbody") == std::string::npos) {
						continue;
					}
					if (Util::IEquals(orig, wantPath)) {
						return;  // already the wanted preset
					}
					auto actor = RE::TESForm::LookupByID<RE::Actor>(id);
					Reload(actor, f.armaId, wantPath, [id, key, want](bool ok) {
						if (ok) {
							Log::Info("GT: " + key + " -> " + want);
							Notify::Send(Notify::Type::GT, RE::TESForm::LookupByID<RE::Actor>(id), "NBCPP: " + key + " - GT preset " + want);
							SMP::Schedule(key, 1.5f);  // NBCPP SMP copies follow the new GT file
						} else {
							Log::Issue(Log::Code::W121_GT, "GT preset " + want + " could not be loaded on " + key + " (file missing?)");
						}
					});
					return;
				}
			});
		}

		std::string ApplyPresetsNearby()
		{
			if (!Installed()) {
				return "GT Softbody is not installed.";
			}
			int n = 0;
			if (auto p = RE::PlayerCharacter::GetSingleton()) {
				ApplyPreset(p);
				++n;
			}
			if (auto lists = RE::ProcessLists::GetSingleton()) {
				for (auto& h : lists->highActorHandles) {
					if (auto a = h.get().get(); a && a->Is3DLoaded()) {
						ApplyPreset(a);
						++n;
					}
				}
			}
			return std::format("GT presets checked on {} character(s).", n);
		}

		std::string UltraProblem()
		{
			if (!Installed()) {
				return "GT Softbody (HDT SMP Object - Simple.esp) is not active";
			}
			if (!UltraSkin()) {
				return "GT Ultra skin not found in HDT SMP Object - Simple.esp (older GT version?)";
			}
			std::error_code ec;
			const auto d = std::filesystem::path("Data") / "meshes";
			if (!std::filesystem::exists(d / "SexLab" / "femalenudesuit_0.nif", ec) || !std::filesystem::exists(d / "SexLab" / "femalenudesuit_1.nif", ec)) {
				return "GT Ultra body meshes (meshes\\SexLab\\femalenudesuit_0/1.nif) not found - build GT Ultra in BodySlide";
			}
			return {};
		}

		bool UltraOn(RE::Actor* a_actor)
		{
			auto base = a_actor ? a_actor->GetActorBase() : nullptr;
			if (!base) {
				return false;
			}
			std::lock_guard ul(g_ultraLock);
			auto it = g_ultra.find(base->GetFormID());
			return it != g_ultra.end() && base->skin == it->second.composite;
		}

		std::string SetUltra(RE::Actor* a_actor, bool a_on, bool a_remember)
		{
			std::string msg;
			NBCPP_TRY_BEGIN
			if (!a_actor) {
				return "No character selected (console click or look at her).";
			}
			if (a_on && !Get().enabled) {
				return "GT tools are switched off (Dashboard / GT & Scenes).";
			}
			auto base = a_actor->GetActorBase();
			if (a_on) {
				if (auto p = UltraProblem(); !p.empty()) {
					return p;
				}
				if (!IsFemale(a_actor)) {
					return "GT Ultra is for female characters.";
				}
				if (!a_actor->IsPlayerRef() && (!base || !base->IsUnique())) {
					return "GT Ultra works on the player and unique NPCs only (it changes the NPC's base record).";
				}
			}
			msg = ApplyUltraToBase(base, a_on);
			if (a_remember) {
				auto s = Get();
				const auto k = BaseKey(base);
				if (!k.empty()) {
					if (a_on && UltraOn(a_actor)) {
						s.ultra.insert(k);
					} else if (!a_on) {
						s.ultra.erase(k);
					}
					Set(s);
				}
			}
			SetStatus(Game::NameFor(a_actor) + ": " + msg);
			Notify::Send(Notify::Type::GT, a_actor, "NBCPP: " + Game::NameFor(a_actor) + " - GT Ultra " + (a_on ? "on" : "off"));
			NBCPP_TRY_END("GT::SetUltra")
			return msg;
		}

		std::string ToggleUltra(RE::Actor* a_actor)
		{
			return SetUltra(a_actor, !UltraOn(a_actor), true);
		}

		std::string ResetPhysics(RE::Actor* a_actor)
		{
			if (!a_actor || !Env::FSMPLoaded()) {
				return "Nothing to reset (no character or no FSMP).";
			}
			const auto id = a_actor->GetFormID();
			const auto name = Game::NameFor(a_actor);
			SMP::QueryPhysicsFiles(a_actor, [id, name](std::vector<SMP::PhysicsFile> files) {
				auto actor = RE::TESForm::LookupByID<RE::Actor>(id);
				for (auto& f : files) {
					Reload(actor, f.armaId, f.file, [](bool) {});
				}
				SetStatus(std::format("physics reset on {} ({} file(s))", name, files.size()));
			});
			if (auto cbpc = RE::TESForm::LookupByID<RE::Actor>(id)) {
				RefreshCbpc(cbpc);
			}
			return "Resetting physics on " + name + " (close the menu).";
		}

		std::string ResetPhysicsEx(RE::Actor* a_actor, bool a_smp, bool a_cbpc, bool a_skipGenitals, std::function<void(int, int)> a_done)
		{
			if (!a_actor) {
				if (a_done) a_done(0, 0);
				return "No character.";
			}
			const auto id = a_actor->GetFormID();
			const auto name = Game::NameFor(a_actor);
			// schlong files belong to Schlong Physics Swapper: reloading them hands the bones back to SMP mid-erection
			const bool skipGen = a_skipGenitals && Env::SPSLoaded() && (!IsFemale(a_actor) || Futa::IsFuta(a_actor));
			bool queried = false;
			if (a_smp && Env::FSMPLoaded()) {
				queried = true;
				SMP::QueryPhysicsFiles(a_actor, [id, name, skipGen, a_done](std::vector<SMP::PhysicsFile> files) {
					NBCPP_TRY_BEGIN
					auto actor = RE::TESForm::LookupByID<RE::Actor>(id);
					int reloaded = 0, skipped = 0;
					for (auto& f : files) {
						if (f.file.empty() || f.armaId == 0) {
							continue;
						}
						if (skipGen && SMP::MovesGenitals(f.file)) {
							++skipped;
							continue;
						}
						if (actor) {
							Reload(actor, f.armaId, f.file, [](bool) {});
							++reloaded;
						}
					}
					Log::Debug(std::format("Reset: {} - {} SMP file(s) reloaded, {} schlong file(s) left to SPS", name, reloaded, skipped));
					if (a_done) a_done(reloaded, skipped);
					NBCPP_TRY_END("ResetPhysicsEx")
				});
			}
			if (a_cbpc) {
				RefreshCbpc(a_actor);
			}
			if (!queried && a_done) {
				a_done(0, 0);
			}
			std::string what = a_smp && a_cbpc ? "SMP + CBPC" : a_smp ? "SMP" : "CBPC";
			if (a_smp && !Env::FSMPLoaded()) {
				what += " (no FSMP: SMP skipped)";
			}
			return "Physics reset on " + name + " (" + what + ")";
		}

		RE::Actor* TargetActor()
		{
			if (auto ref = RE::Console::GetSelectedRef(); ref) {
				if (auto a = ref->As<RE::Actor>()) {
					return a;
				}
			}
			auto player = RE::PlayerCharacter::GetSingleton();
			auto lists = RE::ProcessLists::GetSingleton();
			if (!player || !lists) {
				return nullptr;
			}
			const auto p = player->GetPosition();
			const float heading = player->data.angle.z;
			const float fx = std::sin(heading), fy = std::cos(heading);
			RE::Actor* best = nullptr;
			float bestDist = 450.0f;
			for (auto& h : lists->highActorHandles) {
				auto a = h.get().get();
				if (!a || a == player || a->IsDead() || !a->Is3DLoaded()) {
					continue;
				}
				const auto q = a->GetPosition();
				const float dx = q.x - p.x, dy = q.y - p.y;
				const float d = std::sqrt(dx * dx + dy * dy);
				if (d < 1.0f || d >= bestDist) {
					continue;
				}
				if ((dx * fx + dy * fy) / d < 0.8f) {
					continue;  // not in front (about 37 degrees)
				}
				best = a;
				bestDist = d;
			}
			return best;
		}

		int WeightModeState()
		{
			return g_weightMode;
		}

		std::vector<Diag::Finding> Checks()
		{
			using L = Diag::Level;
			std::vector<Diag::Finding> out;
			if (!Installed()) {
				out.push_back({ L::Info, "GT Softbody not active - GT features are off." });
				return out;
			}
			out.push_back({ L::Ok, "GT Softbody found." });
			std::error_code ec;
			if (!std::filesystem::exists(std::filesystem::path("Data") / "meshes" / "actors" / "character" / "character assets" / "softbodyFix.xml", ec)) {
				out.push_back({ L::Warn, "GT's softbodyFix.xml not found as loose file - GT presets / Lab need GT's xml files." });
			}
			const auto s = Get();
			const auto shape = Shape::Get();
			const bool nbcppChooses = !s.presets.empty() || (shape.enabled && (shape.zones[Shape::kBreasts].enabled || shape.zones[Shape::kButt].enabled));
			if (g_weightMode == 1) {
				out.push_back({ nbcppChooses ? L::Warn : L::Info,
					"GT's weight-based preset choice is ON (GT Softbody MCM > Settings > Mode). It replaces GT presets when weight changes"
					+ std::string(nbcppChooses ? " - set it to Disable so NBCPP's GT presets / shape mode keep working." : ".") });
			} else if (g_weightMode == 0) {
				out.push_back({ L::Ok, "GT's weight-based preset choice is off." });
			} else {
				out.push_back({ L::Info, "GT's weight-based preset mode not read yet (load a save)." });
			}
			if (auto p = UltraProblem(); !p.empty()) {
				out.push_back({ L::Info, "GT Ultra: " + p });
			} else {
				std::size_t n = 0;
				{
					std::lock_guard ul(g_ultraLock);
					n = g_ultra.size();
				}
				out.push_back({ L::Ok, std::format("GT Ultra available ({} character(s) switched).", n) });
			}
			out.push_back({ L::Info, "GT's physics-reset hotkey defaults to ~ (console key). NBCPP has its own reset: tab (Auto) Reset Physics (button, hotkey, automatic)." });
			return out;
		}

		std::string LastStatus()
		{
			std::lock_guard l(g_statusLock);
			return g_status;
		}

		void Init()
		{
			Load();
			std::string how;
			const bool on = GT::PluginActive(kPlugin, &how);
			Log::Info(std::string("GT Softbody (") + kPlugin + "): " + how + (on ? "" : " - GT features off"));
		}

		void OnGameLoaded()
		{
			NBCPP_TRY_BEGIN
			const auto s = Get();
			// restore bases switched in another save that are not on the list, then apply the list
			std::lock_guard ul(g_ultraLock);
			for (auto it = g_ultra.begin(); it != g_ultra.end();) {
				auto base = RE::TESForm::LookupByID<RE::TESNPC>(it->first);
				if (base && !s.ultra.count(BaseKey(base))) {
					base->skin = it->second.original;
					it = g_ultra.erase(it);
				} else {
					++it;
				}
			}
			if (s.enabled && !s.ultra.empty() && UltraProblem().empty()) {
				for (auto& k : s.ultra) {
					if (auto base = BaseFromKey(k)) {
						ApplyUltraToBase(base, true);
					} else {
						Log::Issue(Log::Code::W122_Ultra, "GT Ultra list: " + k + " not found (plugin removed?)");
					}
				}
			}
			if (Installed()) {
				Scheduler::Schedule("gt:weightmode", 6.0f, []() {
					auto dh = RE::TESDataHandler::GetSingleton();
					auto form = dh ? dh->LookupForm(0x818, kPlugin) : nullptr;
					auto args = RE::MakeFunctionArguments();
					if (!form || !Papyrus::CallMethod(form, "SoftbodySmpGlobalData", "GetWeightMode", args, [](const RE::BSScript::Variable& r) {
							g_weightMode = r.IsInt() ? (r.GetSInt() != 0 ? 1 : 0) : -1;
						})) {
						g_weightMode = -1;
					}
				});
				if (s.enabled && s.applyPresets && !s.presets.empty()) {
					Scheduler::Schedule("gt:presets", 8.0f, []() { ApplyPresetsNearby(); });
				}
			}
			NBCPP_TRY_END("GT::OnGameLoaded")
		}
	}

	// ======================================================================== Scenes (OStim)
	namespace Scenes
	{
		namespace
		{
			std::mutex g_activeLock;
			std::map<RE::FormID, Active> g_active;
			std::string g_status = "-";
			std::atomic<bool> g_scanning{ false };
			std::atomic<bool> g_sinkAdded{ false };
			using SceneClock = std::chrono::steady_clock;
			std::map<RE::FormID, SceneClock::time_point> g_endedAt;  // (g_activeLock) when a tracked scene ended
			SceneClock::time_point g_lastScanDone{};                  // (g_activeLock) last finished check
			SceneClock::time_point g_scanStarted{};                   // (g_activeLock) running check started
			SceneClock::time_point g_staleSince{};                    // (g_activeLock) first time a check was missing
			bool g_haveScan{ false };                                 // (g_activeLock)
			constexpr auto kAfterSceneQuiet = std::chrono::seconds(8);  // OStim redresses after the end
			std::set<RE::FormID> g_ignored;                           // (g_activeLock) complete ignore: in a scene now
			std::map<RE::FormID, std::string> g_pre;                  // (g_activeLock) pre-NBCPP physics now: id -> key
			RE::SpellItem* g_togglePlayer{ nullptr };
			RE::SpellItem* g_toggleNpc{ nullptr };
			std::vector<std::string> g_sceneProfiles;  // regions with a scene profile file
			std::atomic<int> g_eventCount{ 0 };
			std::string g_lastEvent;

			void SetStatus(const std::string& s)
			{
				{
					std::lock_guard l(g_activeLock);
					g_status = s;
				}
				Log::Info("Scenes: " + s);
			}

			void FindToggleSpells()
			{
				g_togglePlayer = g_toggleNpc = nullptr;
				auto dh = RE::TESDataHandler::GetSingleton();
				if (!dh || !GT::PluginActive("3BBB.esp")) {
					return;
				}
				for (auto* sp : dh->GetFormArray<RE::SpellItem>()) {
					auto file = sp ? sp->GetFile(0) : nullptr;
					if (!file || !Util::IEquals(file->GetFilename(), "3BBB.esp")) {
						continue;
					}
					const std::string name = sp->GetFullName() ? sp->GetFullName() : "";
					if (!Util::IContains(name, "Physics Toggle")) {
						continue;
					}
					if (Util::IContains(name, "Player")) {
						g_togglePlayer = sp;
					} else if (Util::IContains(name, "NPC")) {
						g_toggleNpc = sp;
					}
				}
			}

			bool Has3baSmp(const std::vector<SMP::PhysicsFile>& a_files)
			{
				for (auto& f : a_files) {
					const auto l = Util::Lower(f.original.empty() ? f.file : f.original);
					if (l.find("3bbb") != std::string::npos || l.find("3ba") != std::string::npos) {
						return true;
					}
				}
				return false;
			}

			void CastToggle(RE::Actor* a_actor)
			{
				auto player = RE::PlayerCharacter::GetSingleton();
				auto spell = a_actor == player ? g_togglePlayer : g_toggleNpc;
				if (!player || !spell || !a_actor) {
					return;
				}
				if (auto caster = player->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) {
					caster->CastSpellImmediate(spell, false, a_actor, 1.0f, false, 0.0f, player);
				}
			}

			// what the integration does when a scene starts (only when it is on); fills a_rec's flags
			void StartActions(RE::Actor* a_actor, Active& rec)
			{
				const auto s = Get();
				rec.acted = true;
				if (s.mode == Mode::KeepCbpc && !g_sceneProfiles.empty() && Shape::CbpcApiState() != 0) {
					Shape::SuspendCbpc(rec.id, true);
					for (auto& region : g_sceneProfiles) {
						CallCbpc(a_actor, "NBCPP_Scene_" + region, 100);
					}
					RefreshCbpc(a_actor);
					rec.cbpcScene = true;
				} else if (s.mode == Mode::SwitchToSmp && Env::SPSLoaded() && (!IsFemale(a_actor) || Futa::IsFuta(a_actor))) {
					// The 3BA toggle swaps the body mesh: Schlong Physics Swapper then rebuilds the schlong (reset / T-pose flash)
					Log::Info("Scenes: " + rec.name + " not switched to 3BA SMP - has a schlong, left to Schlong Physics Swapper");
				} else if (s.mode == Mode::SwitchToSmp && !GT::IsGTBody(a_actor)) {
					if ((a_actor->IsPlayerRef() ? g_togglePlayer : g_toggleNpc) && Env::FSMPLoaded()) {
						const auto id = rec.id;
						SMP::QueryPhysicsFiles(a_actor, [id](std::vector<SMP::PhysicsFile> files) {
							if (Has3baSmp(files)) {
								return;  // already SMP
							}
							Scheduler::Schedule(std::format("scenes:on:{:08X}", id), 0.0f, [id]() {
								auto a = RE::TESForm::LookupByID<RE::Actor>(id);
								if (!a) {
									return;
								}
								CastToggle(a);
								std::lock_guard l(g_activeLock);
								if (auto it = g_active.find(id); it != g_active.end()) {
									it->second.toggledSmp = true;
								}
								Log::Info("Scenes: " + Game::NameFor(a) + " switched to 3BA SMP");
							});
						});
					}
				}
				if (s.ultra && IsFemale(a_actor) && GT::IsGTBody(a_actor) && !GT::UltraOn(a_actor) && GT::UltraProblem().empty()) {
					GT::SetUltra(a_actor, true, false);
					rec.ultra = GT::UltraOn(a_actor);
				}
				Notify::Send(Notify::Type::Scene, a_actor, std::format("NBCPP: {} - scene started{}{}", rec.name, rec.cbpcScene ? ", scene physics on" : "", rec.ultra ? ", GT Ultra on" : ""));
			}

			void End(const Active& a_rec)
			{
				auto actor = RE::TESForm::LookupByID<RE::Actor>(a_rec.id);
				if (!actor) {
					return;
				}
				if (a_rec.cbpcScene) {
					for (auto& region : g_sceneProfiles) {
						CallCbpc(actor, "NBCPP_Scene_" + region, 0);
					}
					RefreshCbpc(actor);
					Shape::SuspendCbpc(a_rec.id, false);  // shape profiles come back
				}
				if (a_rec.toggledSmp) {
					const auto id = a_rec.id;
					SMP::QueryPhysicsFiles(actor, [id](std::vector<SMP::PhysicsFile> files) {
						if (!Has3baSmp(files)) {
							return;  // the user / 3BA already switched back
						}
						Scheduler::Schedule(std::format("scenes:off:{:08X}", id), 0.0f, [id]() {
							if (auto a = RE::TESForm::LookupByID<RE::Actor>(id)) {
								CastToggle(a);
								Log::Info("Scenes: " + Game::NameFor(a) + " back to CBPC");
							}
						});
					});
				}
				if (a_rec.ultra) {
					GT::SetUltra(actor, false, false);
				}
				if (a_rec.acted) {
					Notify::Send(Notify::Type::Scene, actor, std::format("NBCPP: {} - scene ended, physics back to normal", a_rec.name));
				}
			}

			// the integration should act for this character now (tracking itself always runs)
			bool WantsActions(const Settings& s, int a_thread, int a_playerThread)
			{
				return Config().enabled && !s.ignoreNbcpp && s.enabled && (s.mode != Mode::Nothing || s.ultra) && (!s.playerScenesOnly || a_thread == a_playerThread);
			}

			// pre-NBCPP physics on / off for characters entering / leaving a scene: one CBPC reload (their exclusion in
			// NBCPP's files), original SMP files back (on) or NBCPP's again after the quiet time (off)
			void SwitchPreNbcpp(const std::vector<std::pair<RE::FormID, std::string>>& a_on, const std::vector<std::pair<RE::FormID, std::string>>& a_off)
			{
				for (auto& [id, key] : a_on) {
					Shape::SuspendCbpc(id, true);
					Engine::Reapply(id, 0.2f);
					SMP::Schedule(key, 0.3f);  // restores the original files (PreNbcppFor)
					Log::Info("Scenes: " + key + " - pre-NBCPP physics for the scene");
				}
				for (auto& [id, key] : a_off) {
					Shape::SuspendCbpc(id, false);
					Engine::Reapply(id, 9.0f);
					SMP::Schedule(key, 9.0f);  // after OStim redressed (SceneBusy)
					Log::Info("Scenes: " + key + " - NBCPP physics back after the scene");
				}
				Notify::SendGlobal(Notify::Type::Scene, a_on.empty() ? "NBCPP: scene ended - NBCPP physics back" : "NBCPP: scene - physics as without NBCPP");
				Scheduler::Schedule("scenes:prenbcpp", 0.0f, []() { Apply::ApplySceneSwitch(); });
			}

			void Process(const std::map<RE::FormID, int>& a_threads)
			{
				int playerThread = -1;
				if (auto p = RE::PlayerCharacter::GetSingleton()) {
					if (auto it = a_threads.find(p->GetFormID()); it != a_threads.end()) {
						playerThread = it->second;
					}
				}
				std::map<RE::FormID, int> inScene;  // every character in any scene (tracking)
				for (auto& [id, thread] : a_threads) {
					if (thread >= 0) {
						inScene[id] = thread;
					}
				}
				std::vector<Active> ended;
				std::vector<RE::FormID> started;
				std::vector<RE::FormID> toAct;  // tracked, integration wants to act, not done yet
				std::vector<std::pair<RE::FormID, std::string>> preOn, preOff;  // pre-NBCPP physics switched on / off
				const auto settings = Get();  // (not under g_activeLock)
				{
					std::lock_guard l(g_activeLock);
					const auto now = SceneClock::now();
					g_lastScanDone = now;
					g_haveScan = true;
					g_staleSince = {};
					for (auto it = g_active.begin(); it != g_active.end();) {
						if (!inScene.count(it->first)) {
							ended.push_back(it->second);
							g_endedAt[it->first] = now;
							it = g_active.erase(it);
						} else {
							++it;
						}
					}
					for (auto& [id, thread] : inScene) {
						auto it = g_active.find(id);
						if (it == g_active.end()) {
							started.push_back(id);
							Active rec;
							rec.id = id;
							if (auto a = RE::TESForm::LookupByID<RE::Actor>(id)) {
								rec.name = Game::NameFor(a);
							}
							g_active[id] = rec;  // tracked from now on (SMP guard), before any action
							g_endedAt.erase(id);
							it = g_active.find(id);
						}
						if (!it->second.acted && WantsActions(settings, thread, playerThread)) {
							toAct.push_back(id);
						}
					}
					for (auto e = g_endedAt.begin(); e != g_endedAt.end();) {
						e = now - e->second > std::chrono::minutes(2) ? g_endedAt.erase(e) : std::next(e);
					}
					// complete ignore / pre-NBCPP physics (respects "Only scenes with the player")
					g_ignored.clear();
					std::map<RE::FormID, std::string> wantPre;
					if (settings.ignoreNbcpp) {
						for (auto& [id, thread] : inScene) {
							if (settings.playerScenesOnly && thread != playerThread) {
								continue;
							}
							g_ignored.insert(id);
							if (settings.preNbcpp && Config().enabled) {
								if (auto a = RE::TESForm::LookupByID<RE::Actor>(id)) {
									wantPre[id] = Game::KeyFor(a);
								}
							}
						}
					}
					for (auto& [id, key] : wantPre) {
						if (!g_pre.count(id)) {
							preOn.push_back({ id, key });
						}
					}
					for (auto& [id, key] : g_pre) {
						if (!wantPre.count(id)) {
							preOff.push_back({ id, key });
						}
					}
					g_pre = std::move(wantPre);
				}
				for (auto& r : ended) {
					End(r);
				}
				if (!started.empty()) {
					Reset::OnScene(Reset::Event::SceneStart, started);
				}
				if (!ended.empty()) {
					std::vector<RE::FormID> endedIds;
					for (auto& r : ended) {
						endedIds.push_back(r.id);
					}
					Reset::OnScene(Reset::Event::SceneEnd, endedIds);
				}
				for (auto id : toAct) {
					auto a = RE::TESForm::LookupByID<RE::Actor>(id);
					if (!a) {
						continue;
					}
					Active rec;
					{
						std::lock_guard l(g_activeLock);
						auto it = g_active.find(id);
						if (it == g_active.end() || it->second.acted) {
							continue;
						}
						rec = it->second;
					}
					StartActions(a, rec);
					std::lock_guard l(g_activeLock);
					if (auto it = g_active.find(id); it != g_active.end()) {
						const bool toggled = it->second.toggledSmp;  // may be set already by the async toggle
						it->second = rec;
						it->second.toggledSmp = it->second.toggledSmp || toggled;
					}
				}
				if (!preOn.empty() || !preOff.empty()) {
					SwitchPreNbcpp(preOn, preOff);
				}
				if (!started.empty() || !ended.empty()) {
					SetStatus(std::format("{} character(s) in OStim scenes ({} started, {} ended)", inScene.size(), started.size(), ended.size()));
				}
				if (!HoldCbpcReload()) {
					Apply::ReleaseHeldReload();  // an Apply during the scene: CBPC reloads now
				}
				bool any = false;
				{
					std::lock_guard l(g_activeLock);
					any = !g_active.empty();
				}
				if (any) {
					Scheduler::Schedule("scenes:poll", 5.0f, []() { Rescan(); });  // also catches a missed end event
				}
			}

			class ModEventSink : public RE::BSTEventSink<SKSE::ModCallbackEvent>
			{
			public:
				static ModEventSink* GetSingleton()
				{
					static ModEventSink s;
					return &s;
				}
				RE::BSEventNotifyControl ProcessEvent(const SKSE::ModCallbackEvent* a_event, RE::BSTEventSource<SKSE::ModCallbackEvent>*) override
				{
					NBCPP_TRY_BEGIN
					if (a_event) {
						const std::string n = a_event->eventName.c_str() ? a_event->eventName.c_str() : "";
						if (Util::IStartsWith(n, "ostim_")) {
							++g_eventCount;
							{
								std::lock_guard l(g_activeLock);
								g_lastEvent = n;
							}
							const auto l = Util::Lower(n);
							if (l.find("start") != std::string::npos || l.find("end") != std::string::npos || l.find("actorschanged") != std::string::npos) {
								Scheduler::Schedule("scenes:scan", 0.5f, []() { Rescan(); });
							}
							if (l.find("scenechanged") != std::string::npos) {
								Reset::OnScene(Reset::Event::SceneChange, {});  // (Auto) Reset Physics: everyone in a scene
							}
						}
					}
					NBCPP_TRY_END("OStim event")
					return RE::BSEventNotifyControl::kContinue;
				}
			};
		}

		Settings Get()
		{
			std::lock_guard l(g_lock);
			return g_sc;
		}

		void EndAllNow();

		int EventsSeen(std::string* a_last)
		{
			if (a_last) {
				std::lock_guard l(g_activeLock);
				*a_last = g_lastEvent;
			}
			return g_eventCount.load();
		}

		std::string TestSmpSwitch(RE::Actor* a_actor, float a_seconds)
		{
			if (!a_actor) {
				return "No character.";
			}
			std::string why;
			if (!SmpSwitchAvailable(&why)) {
				return "3BA SMP switch not available: " + why;
			}
			const auto id = a_actor->GetFormID();
			CastToggle(a_actor);
			Scheduler::Schedule(std::format("scenes:test:{:08X}", id), a_seconds, [id]() {
				if (auto a = RE::TESForm::LookupByID<RE::Actor>(id)) {
					CastToggle(a);
				}
			});
			return std::format("3BA physics toggle cast on {} - switches back after {:.0f} s. Breasts / butt should change between CBPC and SMP.", Game::NameFor(a_actor), a_seconds);
		}

		void EndAll()
		{
			// end everything NBCPP changed (on the game thread - may be called from the menu);
			// the next check starts again with the current settings
			Scheduler::Schedule("scenes:endall", 0.0f, []() {
				NBCPP_TRY_BEGIN
				EndAllNow();
				NBCPP_TRY_END("Scenes::EndAll")
			});
		}

		void EndAllNow()
		{
			// undo what the integration did, but keep tracking who is in a scene (SMP guard)
			std::vector<Active> all;
			{
				std::lock_guard l(g_activeLock);
				for (auto& [_, r] : g_active) {
					if (r.acted) {
						all.push_back(r);
					}
					const auto id = r.id;
					const auto name = r.name;
					r = Active{};
					r.id = id;
					r.name = name;
				}
			}
			for (auto& r : all) {
				End(r);
			}
		}

		void Set(const Settings& a_settings)
		{
			const auto old = Get();
			{
				std::lock_guard l(g_lock);
				g_sc = a_settings;
			}
			SaveSoon();
			WriteProfiles();
			if (old.enabled && (!a_settings.enabled || old.mode != a_settings.mode || old.ultra != a_settings.ultra || old.presets != a_settings.presets ||
								   (a_settings.ignoreNbcpp && !old.ignoreNbcpp))) {
				EndAll();
			}
			if (old.enabled != a_settings.enabled || old.mode != a_settings.mode || old.ultra != a_settings.ultra || old.presets != a_settings.presets ||
				old.playerScenesOnly != a_settings.playerScenesOnly || old.ignoreNbcpp != a_settings.ignoreNbcpp || old.preNbcpp != a_settings.preNbcpp) {
				Scheduler::Schedule("scenes:rescan", 0.5f, []() { Rescan(); });  // act (again) with the new settings
			}
		}

		bool OStimInstalled()
		{
			// OStim NG = OStim.esp + OStim.dll; either one is enough
			return ModActive("OStim.esp") || Env::ModuleLoaded("OStim.dll");
		}

		bool SmpSwitchAvailable(std::string* a_why)
		{
			if (!ModActive("3BBB.esp")) {
				if (a_why) {
					*a_why = "CBBE 3BA (3BBB.esp) not active";
				}
				return false;
			}
			if (!g_toggleNpc && !g_togglePlayer) {
				if (a_why) {
					*a_why = "3BA physics toggle spells not found in 3BBB.esp";
				}
				return false;
			}
			if (!Env::FSMPLoaded()) {
				if (a_why) {
					*a_why = "Faster HDT-SMP not loaded";
				}
				return false;
			}
			return true;
		}

		bool InScene(RE::FormID a_id)
		{
			std::lock_guard l(g_activeLock);
			return g_active.count(a_id) > 0;
		}

		bool SceneBusy(RE::FormID a_id)
		{
			std::lock_guard l(g_activeLock);
			if (g_active.count(a_id)) {
				return true;
			}
			auto it = g_endedAt.find(a_id);
			return it != g_endedAt.end() && SceneClock::now() - it->second < kAfterSceneQuiet;
		}

		bool IgnoreFor(RE::FormID a_id)
		{
			std::lock_guard l(g_activeLock);
			return g_ignored.count(a_id) > 0;
		}

		bool PreNbcppFor(RE::FormID a_id)
		{
			std::lock_guard l(g_activeLock);
			return g_pre.count(a_id) > 0;
		}

		bool HoldCbpcReload()
		{
			std::lock_guard l(g_activeLock);
			return !g_ignored.empty();
		}

		std::string PreNbcppExclusion()
		{
			std::vector<std::string> keys;
			{
				std::lock_guard l(g_activeLock);
				for (auto& [_, key] : g_pre) {
					keys.push_back(key);
				}
			}
			return keys.empty() ? std::string{} : Futa::ExcludeConditionFor(keys);
		}

		bool SceneStateFresh(float a_maxAgeSeconds)
		{
			if (!OStimInstalled()) {
				return true;
			}
			const auto now = SceneClock::now();
			{
				std::lock_guard l(g_activeLock);
				if (g_haveScan && now - g_lastScanDone < std::chrono::duration<float>(a_maxAgeSeconds)) {
					return true;
				}
				if (g_staleSince == SceneClock::time_point{}) {
					g_staleSince = now;
				} else if (now - g_staleSince > std::chrono::seconds(15)) {
					return true;  // OStim does not answer: do not block SMP for good
				}
			}
			Scheduler::Schedule("scenes:fresh", 0.0f, []() { Rescan(); });
			return false;
		}

		std::vector<Active> ActiveActors()
		{
			std::lock_guard l(g_activeLock);
			std::vector<Active> out;
			for (auto& [_, r] : g_active) {
				out.push_back(r);
			}
			return out;
		}

		std::string WriteProfiles()
		{
			std::string status;
			NBCPP_TRY_BEGIN
			const auto s = Get();
			std::set<std::string> keep;
			std::vector<std::string> regions;
			int changed = 0;
			if (s.enabled && s.mode == Mode::KeepCbpc) {
				auto& store = Store::Get();
				std::lock_guard g(store.lock);
				auto& lib = PresetLibrary::Get();
				auto& data = CbpcData::Get();
				auto baseLookup = [&](const std::string& alias, const std::string& param) { return data.BaseValue(alias, param); };
				auto baseParams = [&](const std::string& alias) { return data.BaseParams(alias); };
				for (auto& [region, presetName] : s.presets) {
					const auto* preset = lib.Find(region, presetName);
					const auto safe = Util::SafeName(region);
					if (!preset || safe.empty()) {
						continue;
					}
					auto res = Resolve::ResolveCbpc(preset->cbpc, preset->simple, data.AliasesForRegion(region), baseLookup, baseParams);
					if (res.values.empty()) {
						continue;
					}
					std::ostringstream o;
					o << "# " << kMarker << " - NBCPP OStim scene profile, do not edit (menu: GT & Scenes)\n";
					o << "UniqueName = NBCPP_Scene_" << safe << "\n\n";
					for (auto& [alias, params] : res.values) {
						if (alias.find_first_of(" \t") != std::string::npos) {
							continue;
						}
						for (auto& [param, v] : params) {
							if (!Resolve::IsGenericParam(param) && std::isfinite(v.w100) && std::isfinite(v.w0)) {
								o << std::format("{}.{} {:.6f} {:.6f}\n", alias, param, v.w100, v.w0);
							}
						}
					}
					const auto fname = "CBPCBounceinterpolationconfig_NBCPP_Scene_" + safe + ".txt";
					const auto path = kPluginDir / fname;
					keep.insert(Util::Lower(fname));
					std::string cur;
					const auto text = o.str();
					if (!(Util::ReadText(path, cur) && cur == text)) {
						std::string err;
						if (!Util::IsOursOrMissing(path, kMarker) || !Util::WriteTextAtomic(path, text, err)) {
							Log::Issue(Log::Code::E023_ShapeFiles, fname + " not written " + err);
							continue;
						}
						++changed;
					}
					regions.push_back(safe);
				}
			}
			std::error_code ec;
			std::vector<std::filesystem::path> stale;
			for (std::filesystem::directory_iterator it(kPluginDir, ec), end; !ec && it != end; it.increment(ec)) {
				const auto lower = Util::Lower(it->path().filename().string());
				if (lower.starts_with("cbpcbounceinterpolationconfig_nbcpp_scene_") && !keep.count(lower) &&
					Util::ReadFirstLine(it->path()).find(kMarker) != std::string::npos) {
					stale.push_back(it->path());
				}
			}
			for (auto& p : stale) {
				std::error_code rec;
				std::filesystem::remove(p, rec);
			}
			g_sceneProfiles = regions;
			status = std::format("Scene profiles: {} region(s){}", regions.size(), changed ? " - new/changed: restart the game once so CBPC reads them" : "");
			NBCPP_TRY_END("Scenes::WriteProfiles")
			return status;
		}

		std::string LastStatus()
		{
			std::lock_guard l(g_activeLock);
			return g_status;
		}

		void Rescan()
		{
			// tracking always runs with OStim installed (SMP guard); WantsActions() decides what the integration does
			if (!OStimInstalled()) {
				return;
			}
			{
				std::lock_guard l(g_activeLock);
				const auto now = SceneClock::now();
				if (g_scanning && now - g_scanStarted < std::chrono::seconds(10)) {
					return;  // a check is running
				}
				g_scanning = true;  // (also takes over a check that never answered)
				g_scanStarted = now;
			}
			std::vector<RE::Actor*> candidates;
			auto player = RE::PlayerCharacter::GetSingleton();
			if (player) {
				candidates.push_back(player);
				if (auto lists = RE::ProcessLists::GetSingleton()) {
					const auto p = player->GetPosition();
					for (auto& h : lists->highActorHandles) {
						auto a = h.get().get();
						if (a && a->Is3DLoaded() && !a->IsDead() && a->GetPosition().GetDistance(p) < 6000.0f) {
							candidates.push_back(a);
						}
					}
				}
			}
			struct Shared
			{
				std::mutex m;
				std::map<RE::FormID, int> threads;
				int pending{ 0 };
			};
			auto shared = std::make_shared<Shared>();
			shared->pending = static_cast<int>(candidates.size());
			auto done = [shared]() {
				std::map<RE::FormID, int> result;
				{
					std::lock_guard l(shared->m);
					if (--shared->pending != 0) {
						return;
					}
					result = shared->threads;
				}
				g_scanning = false;
				if (auto task = SKSE::GetTaskInterface()) {
					task->AddTask([result]() {
						NBCPP_TRY_BEGIN
						Process(result);
						NBCPP_TRY_END("Scenes::Process")
					});
				}
			};
			if (candidates.empty()) {
				g_scanning = false;
				Process({});
				return;
			}
			for (auto* a : candidates) {
				const auto id = a->GetFormID();
				RE::Actor* act = a;
				auto args = RE::MakeFunctionArguments(std::move(act));
				if (!Papyrus::Call("OActor", "GetThreadID", args, [shared, id, done](const RE::BSScript::Variable& r) {
						{
							std::lock_guard l(shared->m);
							shared->threads[id] = r.IsInt() ? r.GetSInt() : -1;
						}
						done();
					})) {
					{
						std::lock_guard l(shared->m);
						shared->threads[id] = -1;
					}
					done();
				}
			}
		}

		void Init()
		{
			NBCPP_TRY_BEGIN
			{
				std::string how;
				GT::PluginActive("OStim.esp", &how);
				Log::Info("OStim.esp: " + how + (Env::ModuleLoaded("OStim.dll") ? ", OStim.dll loaded" : ", OStim.dll not loaded") +
						  (OStimInstalled() ? " -> scene integration available" : " -> scene integration off"));
			}
			FindToggleSpells();
			if (!g_sinkAdded.exchange(true)) {
				if (auto src = SKSE::GetModCallbackEventSource()) {
					src->AddEventSink(ModEventSink::GetSingleton());
				}
			}
			WriteProfiles();
			if (Get().enabled && !OStimInstalled()) {
				Log::Issue(Log::Code::W120_Scenes, "OStim integration is on but OStim.esp is not active - nothing happens");
			}
			NBCPP_TRY_END("Scenes::Init")
		}

		void OnGameLoaded()
		{
			{
				std::lock_guard l(g_activeLock);
				g_active.clear();
			}
			g_scanning = false;
			{
				std::lock_guard l(g_activeLock);
				g_endedAt.clear();
				g_ignored.clear();
				if (!g_pre.empty()) {
					Apply::Request(2.0f);  // files may still leave out characters of the old scene
				}
				g_pre.clear();
				g_haveScan = false;
				g_staleSince = {};
			}
			if (OStimInstalled()) {
				Scheduler::Schedule("scenes:scan", 6.0f, []() { Rescan(); });
			}
		}
	}
}
