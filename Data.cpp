#include "Data.h"
#include "CbpcData.h"
#include "Backup.h"
#include "Engines.h"
#include "Config.h"
#include "Game.h"
#include "Log.h"
#include "Util.h"

namespace NBCPP
{
	// ------------------------------------------------------------------ runtime cache
	namespace RuntimeCache
	{
		namespace
		{
			std::mutex g_lock;
			std::map<std::string, std::set<RE::FormID>> g_members;
		}

		bool Matches(const std::string& a_ruleId, RE::FormID a_actor)
		{
			std::lock_guard l(g_lock);
			auto it = g_members.find(a_ruleId);
			return it != g_members.end() && it->second.count(a_actor) > 0;
		}

		bool Set(const std::string& a_ruleId, RE::FormID a_actor, bool a_match)
		{
			std::lock_guard l(g_lock);
			auto& set = g_members[a_ruleId];
			return a_match ? set.insert(a_actor).second : set.erase(a_actor) > 0;
		}

		std::vector<RE::FormID> Members(const std::string& a_ruleId)
		{
			std::lock_guard l(g_lock);
			auto it = g_members.find(a_ruleId);
			return it == g_members.end() ? std::vector<RE::FormID>{} : std::vector<RE::FormID>(it->second.begin(), it->second.end());
		}

		void Clear()
		{
			std::lock_guard l(g_lock);
			g_members.clear();
		}
	}

	namespace
	{
		std::string CondForm(const std::string& fn, const std::string& arg)
		{
			return fn + "(" + arg + ")";
		}

		std::optional<bool> OptBool(const Json::Value& v, std::string_view key)
		{
			auto x = v.Get(key);
			if (!x || x->IsNull()) {
				return std::nullopt;
			}
			if (x->IsBool()) {
				return x->b;
			}
			return std::nullopt;
		}

		std::optional<float> OptNum(const Json::Value& v, std::string_view key)
		{
			auto x = v.Get(key);
			if (!x || !x->IsNumber()) {
				return std::nullopt;
			}
			return static_cast<float>(x->n);
		}

		Rule ParseRule(const Json::Value& j, const std::string& source)
		{
			Rule r;
			r.raw = j;
			r.source = source;
			r.name = j.GetString("name", "Rule");
			r.enabled = j.GetBool("enabled", true);
			r.priority = std::clamp(static_cast<int>(j.GetNumber("priority", 0)), 0, 39);
			r.sex = Util::Lower(j.GetString("sex", ""));
			if (r.sex == "any") {
				r.sex.clear();
			}
			r.races = j.GetStringList("races");
			r.factions = j.GetStringList("factions");
			r.keywords = j.GetStringList("keywords");
			r.npcs = j.GetStringList("npcs");
			r.actorBases = j.GetStringList("actorBases");
			r.player = OptBool(j, "player");
			r.follower = OptBool(j, "follower");
			r.unique = OptBool(j, "unique");
			{
				const auto f = Util::Lower(j.GetString("futa", ""));
				r.futa = f == "only" ? 1 : f == "exclude" ? 2 : 0;
			}
			r.weightMin = OptNum(j, "weightMin");
			r.weightMax = OptNum(j, "weightMax");
			if (auto bm = j.Get("bodyMorph"); bm && bm->IsObject()) {
				BodyMorphCond c;
				c.morph = bm->GetString("name", "");
				c.min = static_cast<float>(bm->GetNumber("min", -1000.0));
				c.max = static_cast<float>(bm->GetNumber("max", 1000.0));
				if (!c.morph.empty()) {
					r.bodyMorph = c;
				}
			}
			if (auto p = j.Get("presets"); p && p->IsObject()) {
				for (std::size_t i = 0; i < p->keys.size(); ++i) {
					auto preset = Util::SafeName(p->items[i].AsString());
					auto region = Util::SafeName(p->keys[i]);
					if (!preset.empty() && !region.empty()) {
						r.presets[region] = preset;
					}
				}
			}
			return r;
		}

		Json::Value RuleToJson(const Rule& r)
		{
			Json::Value j = r.raw.IsObject() ? r.raw : Json::Value::MakeObject();
			auto list = [](const std::vector<std::string>& v) {
				auto a = Json::Value::MakeArray();
				for (auto& s : v) {
					a.Push(Json::Value::Str(s));
				}
				return a;
			};
			auto opt = [&](const char* key, const std::optional<bool>& b) {
				j.Set(key, b ? Json::Value::Bool(*b) : Json::Value{});
			};
			j.Set("name", Json::Value::Str(r.name));
			j.Set("enabled", Json::Value::Bool(r.enabled));
			j.Set("priority", Json::Value::Num(r.priority));
			j.Set("sex", Json::Value::Str(r.sex.empty() ? "any" : r.sex));
			j.Set("races", list(r.races));
			j.Set("factions", list(r.factions));
			j.Set("keywords", list(r.keywords));
			j.Set("npcs", list(r.npcs));
			j.Set("actorBases", list(r.actorBases));
			opt("player", r.player);
			opt("follower", r.follower);
			opt("unique", r.unique);
			j.Set("futa", r.futa == 1 ? Json::Value::Str("only") : r.futa == 2 ? Json::Value::Str("exclude") : Json::Value{});
			j.Set("weightMin", r.weightMin ? Json::Value::Num(*r.weightMin) : Json::Value{});
			j.Set("weightMax", r.weightMax ? Json::Value::Num(*r.weightMax) : Json::Value{});
			if (r.bodyMorph) {
				auto bm = Json::Value::MakeObject();
				bm.Set("name", Json::Value::Str(r.bodyMorph->morph));
				bm.Set("min", Json::Value::Num(r.bodyMorph->min));
				bm.Set("max", Json::Value::Num(r.bodyMorph->max));
				j.Set("bodyMorph", bm);
			} else {
				j.Set("bodyMorph", Json::Value{});
			}
			auto p = Json::Value::MakeObject();
			for (auto& [region, preset] : r.presets) {
				p.Set(region, Json::Value::Str(preset));
			}
			j.Set("presets", p);
			return j;
		}

		bool ReadJson(const std::filesystem::path& path, Json::Value& out, bool& exists)
		{
			std::error_code ec;
			exists = std::filesystem::exists(path, ec);
			if (!exists) {
				return false;
			}
			std::string text, err;
			if (!Util::ReadText(path, text)) {
				Log::Issue(Log::Code::E016_JsonInvalid, path.filename().string() + ": cannot open");
				return false;
			}
			if (!Json::Parse(text, out, err)) {
				Log::Issue(Log::Code::E016_JsonInvalid, path.filename().string() + ": " + err);
				return false;
			}
			return true;
		}
	}

	std::string Rule::NativeConditions() const
	{
		std::vector<std::string> ands;
		bool impossible = false;  // a list had only unreadable entries: the rule must match nobody, never everybody
		auto group = [&](const std::vector<std::string>& items, const std::function<std::string(const std::string&)>& fn) {
			std::string g;
			for (auto& raw : items) {
				auto item = Util::Trim(raw);
				if (!SafeConditionArg(item)) {
					Log::Debug(std::format("rule '{}': '{}' contains characters CBPC cannot read - ignored", name, item));
					continue;
				}
				g += (g.empty() ? "" : " OR ") + fn(item);
			}
			if (!g.empty()) {
				ands.push_back(g);
			} else if (!items.empty()) {
				impossible = true;
			}
		};
		if (sex == "female") {
			ands.push_back("IsFemale()");
		} else if (sex == "male") {
			ands.push_back("IsMale()");
		}
		group(races, [](const std::string& x) { return x.find('|') != std::string::npos ? CondForm("IsRaceFormId", x) : CondForm("IsRaceName", x); });
		group(factions, [](const std::string& x) { return CondForm("IsInFaction", x); });
		group(keywords, [](const std::string& x) { return x.find('|') != std::string::npos ? CondForm("HasKeywordId", x) : CondForm("HasKeywordName", x); });
		group(npcs, [](const std::string& x) { return CondForm("ActorFormId", x); });
		group(actorBases, [](const std::string& x) { return CondForm("IsActorBase", x); });
		if (player) {
			ands.push_back(*player ? "IsPlayer()" : "NOT IsPlayer()");
		}
		if (follower) {
			ands.push_back(*follower ? "IsPlayerTeammate()" : "NOT IsPlayerTeammate()");
		}
		if (unique) {
			ands.push_back(*unique ? "IsUnique()" : "NOT IsUnique()");
		}
		if (futa == 1) {
			const auto only = Futa::OnlyCondition();
			if (only == kNeverCondition) {
				impossible = true;  // no futa known yet
			} else {
				ands.push_back(only);
			}
		} else if (futa == 2) {
			if (auto ex = Futa::ExcludeCondition(); !ex.empty()) {
				ands.push_back(ex);
			}
		}
		if (impossible) {
			return std::string(kNeverCondition);  // never true
		}
		std::string out;
		for (auto& a : ands) {
			out = AndConditions(out, a);
		}
		return out.empty() ? "IsFemale() OR IsMale()" : out;  // matches everybody
	}

	Store& Store::Get()
	{
		static Store instance;
		return instance;
	}

	std::string Store::ConditionFor(const std::string& a_key)
	{
		return a_key == "Player" ? "IsPlayer()" : "ActorFormId(" + a_key + ")";
	}

	bool Store::IsRuntimeKey(const std::string& a_key)
	{
		return a_key.size() == 8 && Util::IStartsWith(a_key, "FF");
	}

	void Store::LoadAll()
	{
		std::lock_guard g(lock);
		NBCPP_TRY_BEGIN
		LoadConfig();
		PresetLibrary::Get().Load();
		CbpcData::Get().Scan();
		MigrateFromNbpp();
		PresetLibrary::Get().Load();  // migration may have added user presets
		LoadManaged();
		LoadRules();
		NBCPP_TRY_END("Store::LoadAll")
		dirty = false;
		loaded = true;
	}

	namespace
	{
		struct TweakField
		{
			const char* key;
			float SimpleParams::*simple;
			float SmpParams::*smp;
			float def;
		};
		const TweakField kTweakFields[] = {
			{ "bounce", &SimpleParams::bounce, nullptr, 1 },
			{ "upDown", &SimpleParams::upDown, nullptr, 1 },
			{ "sideToSide", &SimpleParams::sideToSide, nullptr, 1 },
			{ "frontBack", &SimpleParams::frontBack, nullptr, 1 },
			{ "rotation", &SimpleParams::rotation, nullptr, 1 },
			{ "stiffness", &SimpleParams::stiffness, nullptr, 1 },
			{ "damping", &SimpleParams::damping, nullptr, 1 },
			{ "range", &SimpleParams::range, nullptr, 1 },
			{ "spread", &SimpleParams::spread, nullptr, 1 },
			{ "tipMovement", &SimpleParams::tipMovement, nullptr, 1 },
			{ "clothed", &SimpleParams::clothed, nullptr, 1 },
			{ "lightArmor", &SimpleParams::lightArmor, nullptr, 1 },
			{ "heavyArmor", &SimpleParams::heavyArmor, nullptr, 1 },
			{ "sag", &SimpleParams::sag, nullptr, 0 },
			{ "lift", &SimpleParams::lift, nullptr, 0 },
			{ "smpWeight", nullptr, &SmpParams::weight, 1 },
			{ "smpGravity", nullptr, &SmpParams::gravity, 1 },
			{ "smpDamping", nullptr, &SmpParams::damping, 1 },
			{ "smpStiffness", nullptr, &SmpParams::stiffness, 1 },
			{ "smpRange", nullptr, &SmpParams::range, 1 },
		};

		Tweak TweakFromJson(const Json::Value& j)
		{
			Tweak t;
			for (auto& f : kTweakFields) {
				float v = static_cast<float>(j.GetNumber(f.key, f.def));
				if (!std::isfinite(v)) {
					v = f.def;
				}
				v = f.def == 0 ? std::clamp(v, -100.0f, 100.0f) : std::clamp(v, 0.0f, 20.0f);
				if (f.simple) {
					t.simple.*(f.simple) = v;
				} else {
					t.smp.*(f.smp) = v;
				}
			}
			t.simple.onNormal = Util::IEquals(j.GetString("mode", "preset"), "normal");
			t.smp.frozen = j.GetBool("smpFrozen", false);
			t.smp.damping = std::max(t.smp.damping, 0.05f);
			return t;
		}

		Json::Value TweakToJson(const Tweak& t)
		{
			auto j = Json::Value::MakeObject();
			j.Set("mode", Json::Value::Str(t.simple.onNormal ? "normal" : "preset"));
			for (auto& f : kTweakFields) {
				const float v = f.simple ? t.simple.*(f.simple) : t.smp.*(f.smp);
				if (std::fabs(v - f.def) > 1e-6f) {
					j.Set(f.key, Json::Value::Num(v));
				}
			}
			if (t.smp.frozen) {
				j.Set("smpFrozen", Json::Value::Bool(true));
			}
			return j;
		}
	}

	void Store::LoadManaged()
	{
		std::lock_guard g(lock);
		npcs.clear();
		managedBroken = false;
		Json::Value root;
		bool exists = false;
		if (!ReadJson(kManagedFile, root, exists)) {
			managedBroken = exists;
			if (exists) {
				Log::Issue(Log::Code::E014_ManagedListParse, "ManagedNPCs.json is not valid - NBCPP will not overwrite it until you fix it");
			}
			return;
		}
		auto list = root.Get("npcs");
		if (!list || !list->IsObject()) {
			return;
		}
		for (std::size_t i = 0; i < list->keys.size(); ++i) {
			auto& key = list->keys[i];
			auto& j = list->items[i];
			ManagedNpc npc;
			npc.raw = j;
			npc.name = j.GetString("name", key);
			if (auto p = j.Get("presets"); p && p->IsObject()) {
				for (std::size_t k = 0; k < p->keys.size(); ++k) {
					auto region = Util::SafeName(p->keys[k]);
					auto preset = Util::SafeName(p->items[k].AsString());
					if (!region.empty() && !preset.empty()) {
						npc.regions[region] = preset;
					}
				}
			}
			if (auto tw = j.Get("tweaks"); tw && tw->IsObject()) {
				for (std::size_t k = 0; k < tw->keys.size(); ++k) {
					auto region = Util::SafeName(tw->keys[k]);
					if (npc.regions.count(region) && tw->items[k].IsObject()) {
						auto t = TweakFromJson(tw->items[k]);
						if (!t.IsNeutral()) {
							npc.tweaks[region] = t;
						}
					}
				}
			}
			if (auto sp = j.Get("smpPresets"); sp && sp->IsObject()) {
				for (std::size_t k = 0; k < sp->keys.size(); ++k) {
					auto region = Util::SafeName(sp->keys[k]);
					auto preset = Util::SafeName(sp->items[k].AsString());
					if (!region.empty() && !preset.empty()) {
						npc.smpPresets[region] = preset;
					}
				}
			}
			if (!npc.IsEmpty()) {
				npcs[key] = std::move(npc);
			}
		}
		Log::Info(std::format("Managed NPCs: {}", npcs.size()));
	}

	bool Store::SaveManaged(std::string& a_msg)
	{
		std::lock_guard g(lock);
		if (managedBroken) {
			a_msg = "ManagedNPCs.json has an error (see log) - not overwritten. Fix or delete it, then use Reload.";
			Log::Issue(Log::Code::E014_ManagedListParse, a_msg);
			return false;
		}
		auto root = Json::Value::MakeObject();
		root.Set("formatVersion", Json::Value::Num(kFormatVersion));
		root.Set("_generatedBy", Json::Value::Str("NBCPP - managed NPCs (key: Player | Plugin.esp|LocalID | FFxxxxxx)"));
		auto list = Json::Value::MakeObject();
		for (auto& [key, npc] : npcs) {
			if (npc.IsEmpty()) {
				continue;
			}
			auto j = npc.raw.IsObject() ? npc.raw : Json::Value::MakeObject();
			j.Set("name", Json::Value::Str(npc.name));
			auto p = Json::Value::MakeObject();
			for (auto& [region, preset] : npc.regions) {
				p.Set(region, Json::Value::Str(preset));
			}
			j.Set("presets", p);
			auto tw = Json::Value::MakeObject();
			for (auto& [region, t] : npc.tweaks) {
				if (npc.regions.count(region) && !t.IsNeutral()) {
					tw.Set(region, TweakToJson(t));
				}
			}
			j.Set("tweaks", tw);
			auto sp = Json::Value::MakeObject();
			for (auto& [region, preset] : npc.smpPresets) {
				sp.Set(region, Json::Value::Str(preset));
			}
			j.Set("smpPresets", sp);
			list.Set(key, j);
		}
		root.Set("npcs", list);
		std::string err;
		if (!Util::WriteTextAtomic(kManagedFile, Json::Write(root), err)) {
			a_msg = "ManagedNPCs.json: " + err;
			Log::Issue(Log::Code::E003_WriteFailed, a_msg);
			return false;
		}
		Backup::Request(Backup::Trigger::Settings, "NPCs / rules");
		return true;
	}

	void Store::LoadRules()
	{
		std::lock_guard g(lock);
		rules.clear();
		disabledPackRules.clear();
		enabledPackRules.clear();
		userRulesBroken = false;

		// rule packs (shipped or added by other mods / users)
		std::error_code ec;
		std::vector<std::filesystem::path> packs;
		if (std::filesystem::exists(kRulesDir, ec)) {
			for (std::filesystem::directory_iterator it(kRulesDir, ec), end; !ec && it != end; it.increment(ec)) {
				if (Util::IEquals(it->path().extension().string(), ".json")) {
					packs.push_back(it->path());
				}
			}
		}
		std::sort(packs.begin(), packs.end());
		for (auto& p : packs) {
			Json::Value root;
			bool exists = false;
			if (!ReadJson(p, root, exists)) {
				continue;
			}
			if (auto list = root.Get("rules"); list && list->IsArray()) {
				for (auto& j : list->items) {
					if (j.IsObject()) {
						rules.push_back(ParseRule(j, p.filename().string()));
					}
				}
			}
		}

		Json::Value root;
		bool exists = false;
		if (ReadJson(kUserRulesFile, root, exists)) {
			for (auto& id : root.GetStringList("disabledPackRules")) {
				disabledPackRules.insert(id);
			}
			for (auto& id : root.GetStringList("enabledPackRules")) {
				enabledPackRules.insert(id);
			}
			if (auto list = root.Get("rules"); list && list->IsArray()) {
				for (auto& j : list->items) {
					if (j.IsObject()) {
						rules.push_back(ParseRule(j, "UserRules.json"));
					}
				}
			}
		} else if (exists) {
			userRulesBroken = true;
		}
		Log::Info(std::format("Rules: {} ({} pack files)", rules.size(), packs.size()));
	}

	bool Store::SaveUserRules(std::string& a_msg)
	{
		std::lock_guard g(lock);
		if (userRulesBroken) {
			a_msg = "UserRules.json has an error (see log) - not overwritten.";
			Log::Issue(Log::Code::E016_JsonInvalid, a_msg);
			return false;
		}
		auto root = Json::Value::MakeObject();
		root.Set("formatVersion", Json::Value::Num(kFormatVersion));
		root.Set("_generatedBy", Json::Value::Str("NBCPP - your rules (edit in game or here)"));
		auto dis = Json::Value::MakeArray();
		for (auto& id : disabledPackRules) {
			dis.Push(Json::Value::Str(id));
		}
		root.Set("disabledPackRules", dis);
		auto en = Json::Value::MakeArray();
		for (auto& id : enabledPackRules) {
			en.Push(Json::Value::Str(id));
		}
		root.Set("enabledPackRules", en);
		auto list = Json::Value::MakeArray();
		for (auto& r : rules) {
			if (r.source == "UserRules.json") {
				list.Push(RuleToJson(r));
			}
		}
		root.Set("rules", list);
		std::string err;
		if (!Util::WriteTextAtomic(kUserRulesFile, Json::Write(root), err)) {
			a_msg = "UserRules.json: " + err;
			Log::Issue(Log::Code::E003_WriteFailed, a_msg);
			return false;
		}
		Backup::Request(Backup::Trigger::Settings, "NPCs / rules");
		return true;
	}

	bool Store::RuleOn(const Rule& a_rule) const
	{
		if (a_rule.source == "UserRules.json") {
			return a_rule.enabled;
		}
		const auto id = a_rule.Id();
		if (disabledPackRules.count(id)) {
			return false;
		}
		return a_rule.enabled || enabledPackRules.count(id) > 0;
	}

	void Store::SetRuleOn(Rule& a_rule, bool a_on)
	{
		if (a_rule.source == "UserRules.json") {
			a_rule.enabled = a_on;
			return;
		}
		const auto id = a_rule.Id();
		disabledPackRules.erase(id);
		enabledPackRules.erase(id);
		if (a_on && !a_rule.enabled) {
			enabledPackRules.insert(id);
		} else if (!a_on && a_rule.enabled) {
			disabledPackRules.insert(id);
		}
	}

	void Store::Assign(const std::string& a_key, const std::string& a_name, const std::string& a_region, const std::string& a_preset)
	{
		std::lock_guard g(lock);
		if (a_preset.empty()) {
			if (auto it = npcs.find(a_key); it != npcs.end()) {
				it->second.regions.erase(a_region);
				it->second.tweaks.erase(a_region);
				if (it->second.IsEmpty()) {
					npcs.erase(it);
				}
			}
		} else {
			auto& npc = npcs[a_key];
			if (!a_name.empty()) {
				npc.name = a_name;
			}
			npc.regions[a_region] = a_preset;
		}
		dirty = true;
	}

	void Store::SetTweak(const std::string& a_key, const std::string& a_region, const Tweak& a_tweak)
	{
		std::lock_guard g(lock);
		auto it = npcs.find(a_key);
		if (it == npcs.end() || !it->second.regions.count(a_region)) {
			return;
		}
		if (a_tweak.IsNeutral()) {
			it->second.tweaks.erase(a_region);
		} else {
			it->second.tweaks[a_region] = a_tweak;
		}
		dirty = true;
	}

	void Store::AssignSmp(const std::string& a_key, const std::string& a_name, const std::string& a_region, const std::string& a_preset)
	{
		std::lock_guard g(lock);
		if (a_preset.empty()) {
			if (auto it = npcs.find(a_key); it != npcs.end()) {
				it->second.smpPresets.erase(a_region);
				if (it->second.IsEmpty()) {
					npcs.erase(it);
				}
			}
		} else {
			auto& npc = npcs[a_key];
			if (!a_name.empty()) {
				npc.name = a_name;
			}
			npc.smpPresets[a_region] = a_preset;
		}
		dirty = true;
	}

	void Store::Unmanage(const std::string& a_key)
	{
		std::lock_guard g(lock);
		npcs.erase(a_key);
		dirty = true;
	}

	std::map<std::string, std::string> EffectivePresets(RE::Actor* a_actor, std::map<std::string, std::string>* a_sources)
	{
		std::map<std::string, std::string> out;
		if (!a_actor) {
			return out;
		}
		auto& store = Store::Get();
		std::lock_guard g(store.lock);
		const auto key = Game::KeyFor(a_actor);
		if (auto it = store.npcs.find(key); it != store.npcs.end()) {
			for (auto& [region, preset] : it->second.regions) {
				out[region] = preset;
				if (a_sources) {
					(*a_sources)[region] = "NPC assignment";
				}
			}
		}
		if (!Config().rulesEnabled) {
			return out;
		}
		std::map<std::string, int> bestPrio;
		for (auto& r : store.rules) {
			if (!store.RuleOn(r)) {
				continue;
			}
			bool match = Evaluate(ParseConditions(r.NativeConditions()), a_actor) == Tri::True;
			if (match && r.IsRuntime()) {
				match = RuntimeCache::Matches(r.Id(), a_actor->GetFormID());
			}
			if (!match) {
				continue;
			}
			for (auto& [region, preset] : r.presets) {
				if (out.count(region) && (!bestPrio.count(region))) {
					continue;  // NPC assignment wins
				}
				auto it = bestPrio.find(region);
				if (it == bestPrio.end() || r.priority >= it->second) {
					bestPrio[region] = r.priority;
					out[region] = preset;
					if (a_sources) {
						(*a_sources)[region] = "rule '" + r.name + "'";
					}
				}
			}
		}
		return out;
	}

	void MigrateFromNbpp()
	{
		NBCPP_TRY_BEGIN
		const auto flag = kRootDir / "migrated_from_nbpp.txt";
		const std::filesystem::path oldManaged{ "Data/SKSE/Plugins/NBPP/ManagedNPCs.txt" };
		const std::filesystem::path oldUser{ "Data/SKSE/Plugins/NBPP/UserPresets" };
		std::error_code ec;
		if (std::filesystem::exists(flag, ec) || std::filesystem::exists(kManagedFile, ec)) {
			return;
		}
		if (!std::filesystem::exists(oldManaged, ec) && !std::filesystem::exists(oldUser, ec)) {
			return;
		}
		int presets = 0, npcCount = 0;
		// presets: copy, never overwrite
		if (std::filesystem::exists(oldUser, ec)) {
			for (std::filesystem::recursive_directory_iterator it(oldUser, ec), end; !ec && it != end; it.increment(ec)) {
				std::error_code ec2;
				if (!it->is_regular_file(ec2) || !Util::IEquals(it->path().extension().string(), ".txt")) {
					continue;
				}
				auto region = it->path().parent_path().filename().string();
				auto dst = kUserPresetDir / region / it->path().filename();
				if (std::filesystem::exists(dst, ec2)) {
					continue;
				}
				std::string text, err;
				if (!Util::ReadText(it->path(), text)) {
					continue;
				}
				// replace the NBPP marker line with ours (the copy is a new NBCPP file)
				auto nl = text.find('\n');
				if (text.rfind("#", 0) == 0 && nl != std::string::npos) {
					text = text.substr(nl + 1);
				}
				text = std::string("# ") + std::string(kUserMarker) + " - imported from NBPP\n" + text;
				if (Util::WriteTextAtomic(dst, text, err)) {
					++presets;
				}
			}
		}
		// managed NPCs
		auto& store = Store::Get();
		for (auto& e : Util::ParseIni(oldManaged)) {
			if (e.section.empty()) {
				continue;
			}
			auto& npc = store.npcs[e.section];
			if (Util::IEquals(e.key, "Name")) {
				npc.name = e.value;
			} else {
				auto region = Util::SafeName(e.key);
				auto preset = Util::SafeName(e.value);
				if (!region.empty() && !preset.empty()) {
					npc.regions[region] = preset;
				}
			}
		}
		std::erase_if(store.npcs, [](const auto& kv) { return kv.second.IsEmpty(); });
		npcCount = static_cast<int>(store.npcs.size());
		std::string msg;
		if (npcCount > 0) {
			store.SaveManaged(msg);
		}
		std::string err;
		Util::WriteTextAtomic(flag, std::format("# {} - NBPP data was imported once ({} NPCs, {} presets). Delete this file to import again.\n", kMarker, npcCount, presets), err);
		Log::Info(std::format("Imported from NBPP: {} NPCs, {} user presets (NBPP files were not changed)", npcCount, presets));
		NBCPP_TRY_END("MigrateFromNbpp")
	}
}
