#include "Distribute.h"
#include "Apply.h"
#include "Backup.h"
#include "CbpcData.h"
#include "Conditions.h"
#include "Config.h"
#include "Data.h"
#include "Game.h"
#include "Log.h"
#include "Notify.h"
#include "Papyrus.h"
#include "Perf.h"
#include "Shape.h"
#include "Util.h"

namespace NBCPP::Distribute
{
	namespace
	{
		const std::filesystem::path kEditIni = kRootDir / "Distribute.ini";
		const std::filesystem::path kActiveIni = kRootDir / "DistributeActive.ini";
		const std::filesystem::path kBodyIni = kRootDir / "DistributeBody.ini";
		const char* kWhoKeys[kWhoCount] = { "Everyone", "Females", "Males", "Named", "Followers", "Player", "Race", "Custom" };

		std::mutex g_lock;
		Settings g_edit;
		std::shared_ptr<const Settings> g_active = std::make_shared<const Settings>();
		std::map<std::string, std::map<std::string, std::map<std::string, BodyStep>>> g_body;  // key -> group -> region -> step
		Stats g_stats;
		std::atomic<bool> g_loaded{ false };
		std::atomic<std::uint32_t> g_hotkey{ 0 };

		std::string Bool(bool b) { return b ? "true" : "false"; }

		std::string Join(const std::vector<std::string>& v)
		{
			std::string s;
			for (auto& x : v) {
				s += (s.empty() ? "" : ", ") + x;
			}
			return s;
		}

		std::vector<std::string> List(const std::string& s)
		{
			std::vector<std::string> out;
			for (auto& x : Util::SplitList(s)) {
				auto t = Util::Trim(x);
				if (!t.empty()) {
					out.push_back(t);
				}
			}
			return out;
		}

		// group names are used as keys in DistributeBody.ini and in file names
		std::string CleanName(std::string a_name)
		{
			for (auto& c : a_name) {
				if (c == '/' || c == ':' || c == ',' || c == '[' || c == ']' || c == '=' || c == ';' || c == '#' || c == '|') {
					c = '_';
				}
			}
			a_name = Util::Trim(a_name);
			return a_name.empty() ? "Group" : a_name.substr(0, 40);
		}

		void Normalize(Settings& s)
		{
			std::set<std::string> used;
			for (auto& g : s.groups) {
				g.name = CleanName(g.name);
				auto base = g.name;
				for (int n = 2; used.count(Util::Lower(g.name)); ++n) {
					g.name = std::format("{} {}", base, n);
				}
				used.insert(Util::Lower(g.name));
				g.priority = std::clamp(g.priority, 0, 39);
				g.steps = std::clamp(g.steps, 2, 20);
				g.who = std::clamp(g.who, 0, kWhoCount - 1);
				g.futa = std::clamp(g.futa, 0, 2);
				g.blend = g.blend == kBody ? kBody : kWeight;
				for (auto it = g.regions.begin(); it != g.regions.end();) {
					it->second.low = Util::Trim(it->second.low);
					it->second.high = Util::Trim(it->second.high);
					it = it->second.low.empty() && it->second.high.empty() ? g.regions.erase(it) : std::next(it);
				}
			}
			s.intervalSeconds = std::clamp(s.intervalSeconds, 10.0f, 3600.0f);
			s.measureWait = std::clamp(s.measureWait, 1.0f, 30.0f);
		}

		Settings Defaults()
		{
			Settings s;
			Group f;
			f.name = "Followers";
			f.who = kFollowers;
			f.priority = 20;
			Group n;
			n.name = "Named women";
			n.who = kNamed;
			n.sex = "female";
			n.priority = 10;
			Group w;
			w.name = "All women";
			w.who = kFemales;
			w.priority = 0;
			s.groups = { w, n, f };
			return s;
		}

		bool ReadSettings(const std::filesystem::path& a_path, Settings& a_out)
		{
			std::string text;
			if (!Util::ReadText(a_path, text)) {
				return false;
			}
			a_out = FromIniText(text);
			return true;
		}

		void WriteUserFile(const std::filesystem::path& a_path, const std::string& a_text)
		{
			std::string err;
			if (!Util::IsOursOrMissing(a_path, kUserMarker) && !Util::IsOursOrMissing(a_path, kMarker)) {
				Log::Issue(Log::Code::E002_FileNotOwned, a_path.filename().string() + " has no NBCPP marker - not overwritten");
				return;
			}
			std::string cur;
			if (Util::ReadText(a_path, cur) && cur == a_text) {
				return;
			}
			if (!Util::WriteTextAtomic(a_path, a_text, err)) {
				Log::Issue(Log::Code::E003_WriteFailed, a_path.filename().string() + ": " + err);
			}
		}

		std::string BodyToIni()
		{
			std::ostringstream o;
			o << "; " << kUserMarker << " - Quick distribute body steps (written by Distribute now). Delete to measure again.\n[Body]\n";
			for (auto& [key, groups] : g_body) {
				if (Store::IsRuntimeKey(key)) {
					continue;  // spawned characters only exist in one save
				}
				std::string line;
				for (auto& [group, regions] : groups) {
					for (auto& [region, st] : regions) {
						line += std::format("{}{}/{}:{}/{}", line.empty() ? "" : ", ", group, region, st.step, st.steps);
					}
				}
				if (!line.empty()) {
					o << key << " = " << line << "\n";
				}
			}
			return o.str();
		}

		void LoadBody()
		{
			bool opened = false;
			auto entries = Util::ParseIni(kBodyIni, &opened);
			if (!opened) {
				return;
			}
			std::lock_guard l(g_lock);
			for (auto& e : entries) {
				if (!Util::IEquals(e.section, "Body")) {
					continue;
				}
				const auto key = Util::Trim(e.key);
				for (auto& item : Util::SplitList(e.value)) {
					// group/region:step/steps
					const auto slash = item.find('/');
					const auto colon = item.find(':', slash == std::string::npos ? 0 : slash);
					const auto slash2 = item.find('/', colon == std::string::npos ? 0 : colon);
					if (slash == std::string::npos || colon == std::string::npos || slash2 == std::string::npos) {
						continue;
					}
					float st{}, n{};
					if (!Util::ParseFloat(Util::Trim(item.substr(colon + 1, slash2 - colon - 1)), st) || !Util::ParseFloat(Util::Trim(item.substr(slash2 + 1)), n)) {
						continue;
					}
					BodyStep b{ std::clamp(static_cast<int>(st), 0, 19), std::clamp(static_cast<int>(n), 2, 20) };
					b.step = std::min(b.step, b.steps - 1);
					g_body[key][Util::Trim(item.substr(0, slash))][Util::Trim(item.substr(slash + 1, colon - slash - 1))] = b;
				}
			}
		}

		std::vector<RE::Actor*> LoadedActors()
		{
			std::vector<std::pair<float, RE::Actor*>> list;
			auto player = RE::PlayerCharacter::GetSingleton();
			if (player && player->Is3DLoaded()) {
				list.push_back({ 0.0f, player });
			}
			if (auto lists = RE::ProcessLists::GetSingleton()) {
				const auto ppos = player ? player->GetPosition() : RE::NiPoint3{};
				for (auto& h : lists->highActorHandles) {
					auto a = h.get().get();
					if (!a || a == player || !a->Is3DLoaded() || a->IsDead()) {
						continue;
					}
					list.push_back({ player ? ppos.GetDistance(a->GetPosition()) : 0.0f, a });
				}
			}
			std::stable_sort(list.begin(), list.end(), [](auto& a, auto& b) { return a.first < b.first; });
			std::vector<RE::Actor*> out;
			for (auto& [d, a] : list) {
				out.push_back(a);
			}
			return out;
		}

		// groups in rank order (lowest first, the last match wins)
		std::vector<const Group*> Ordered(const Settings& s)
		{
			std::vector<const Group*> out;
			for (auto& g : s.groups) {
				if (g.enabled && g.HasPresets()) {
					out.push_back(&g);
				}
			}
			std::stable_sort(out.begin(), out.end(), [](const Group* a, const Group* b) { return a->priority < b->priority; });
			return out;
		}

		bool Matches(const Group& g, RE::Actor* a_actor)
		{
			const auto cond = g.Conditions();
			return !cond.empty() && Evaluate(ParseConditions(cond), a_actor) == Tri::True;
		}

		const Group* Winner(const Settings& s, RE::Actor* a_actor, const std::string& a_region)
		{
			if (!s.enabled) {
				return nullptr;
			}
			const Group* best = nullptr;
			for (auto* g : Ordered(s)) {
				auto it = g->regions.find(a_region);
				if (it == g->regions.end() || (it->second.low.empty() && it->second.high.empty())) {
					continue;
				}
				if (Matches(*g, a_actor)) {
					best = g;
				}
			}
			return best;
		}

		std::set<std::string> RegionsOf(const Settings& s)
		{
			std::set<std::string> out;
			for (auto& g : s.groups) {
				for (auto& [r, p] : g.regions) {
					out.insert(r);
				}
			}
			return out;
		}

		std::optional<BodyStep> StepOf(const std::string& a_key, const std::string& a_group, const std::string& a_region)
		{
			std::lock_guard l(g_lock);
			auto a = g_body.find(a_key);
			if (a == g_body.end()) {
				return std::nullopt;
			}
			auto b = a->second.find(a_group);
			if (b == a->second.end()) {
				return std::nullopt;
			}
			auto c = b->second.find(a_region);
			if (c == b->second.end()) {
				return std::nullopt;
			}
			return c->second;
		}

		float ActorWeight(RE::Actor* a_actor)
		{
			auto base = a_actor ? a_actor->GetActorBase() : nullptr;
			return base ? std::clamp(base->weight / 100.0f, 0.0f, 1.0f) : 0.5f;
		}

		std::string Describe(const Group& g, const RegionPair& p, RE::Actor* a_actor, const std::string& a_region)
		{
			const auto lo = p.low.empty() ? std::string("normal") : p.low;
			const auto hi = p.high.empty() ? std::string("normal") : p.high;
			if (g.blend == kBody) {
				if (auto st = StepOf(Game::KeyFor(a_actor), g.name, a_region)) {
					return std::format("{} ~ {} step {}/{}", lo, hi, st->step + 1, st->steps);
				}
				return std::format("{} ~ {} (weight {:.0f}, not measured yet)", lo, hi, ActorWeight(a_actor) * 100.0f);
			}
			return std::format("{} ~ {} (weight {:.0f})", lo, hi, ActorWeight(a_actor) * 100.0f);
		}

		std::map<std::string, Effective> EffectiveWith(const Settings& s, RE::Actor* a_actor)
		{
			std::map<std::string, Effective> out;
			if (!a_actor) {
				return out;
			}
			std::map<std::string, std::string> sources;
			auto eff = EffectivePresets(a_actor, &sources);
			for (auto& [region, preset] : eff) {
				out[region] = { preset, sources[region] };
			}
			if (!Config().enabled) {
				return out;
			}
			for (auto& region : RegionsOf(s)) {
				auto* g = Winner(s, a_actor, region);
				if (!g) {
					continue;
				}
				const auto src = sources.count(region) ? sources[region] : std::string{};
				if (src == "NPC assignment" || (!src.empty() && !s.overRules)) {
					continue;
				}
				out[region] = { Describe(*g, g->regions.at(region), a_actor, region), "Quick distribute '" + g->name + "'" };
			}
			return out;
		}

		std::string Flatten(const std::map<std::string, Effective>& m)
		{
			std::string s;
			for (auto& [r, e] : m) {
				s += r + "=" + e.preset + "@" + e.source + ";";
			}
			return s;
		}

		int ZoneForRegion(const std::string& a_region)
		{
			const auto s = Shape::Get();
			for (int z = 0; z < Shape::kZones; ++z) {
				if (Util::IEquals(s.zones[static_cast<std::size_t>(z)].region, a_region)) {
					return z;
				}
			}
			for (int z = 0; z < Shape::kZones; ++z) {
				if (Util::IEquals(Shape::DefaultRegion(z), a_region)) {
					return z;
				}
			}
			return -1;
		}

		std::string Now()
		{
			auto t = std::time(nullptr);
			std::tm tm{};
			localtime_s(&tm, &t);
			return std::format("{:02}:{:02}:{:02}", tm.tm_hour, tm.tm_min, tm.tm_sec);
		}

		void ScheduleInterval();

		// body mode, second half: measured sizes -> steps, then one apply
		void FinishBody(std::vector<RE::FormID> a_ids, std::vector<RE::FormID> a_wanted, std::map<std::string, std::string> a_before, std::string a_reason, int a_try)
		{
			std::shared_ptr<const Settings> act;
			{
				std::lock_guard l(g_lock);
				act = g_active;
			}
			// measuring runs in the background: wait a bit more when bodies are still being read
			int missing = 0;
			for (auto id : a_wanted) {
				missing += Shape::InfoFor(id) ? 0 : 1;
			}
			if (missing > 0 && a_try < 4) {
				Scheduler::Schedule("dist:finish", act->measureWait, [a_ids, a_wanted, a_before, a_reason, a_try]() { FinishBody(a_ids, a_wanted, a_before, a_reason, a_try + 1); });
				return;
			}
			int measured = 0;
			std::map<std::string, std::map<std::string, std::map<std::string, BodyStep>>> fresh;
			for (auto id : a_ids) {
				auto actor = RE::TESForm::LookupByID<RE::Actor>(id);
				if (!actor) {
					continue;
				}
				auto info = Shape::InfoFor(id);
				const auto key = Game::KeyFor(actor);
				for (auto& region : RegionsOf(*act)) {
					auto* g = Winner(*act, actor, region);
					if (!g || g->blend != kBody) {
						continue;
					}
					const int z = ZoneForRegion(region);
					if (!info || z < 0 || info->t[static_cast<std::size_t>(z)] < 0.0f) {
						continue;  // not measured: the weight blend of the group stays
					}
					fresh[key][g->name][region] = { StepFor(info->t[static_cast<std::size_t>(z)], g->steps), g->steps };
					++measured;
				}
			}
			std::string bodyText;
			{
				std::lock_guard l(g_lock);
				for (auto& [key, groups] : fresh) {
					g_body[key] = groups;  // a character's steps are replaced as a whole
				}
				// drop steps of groups that no longer exist or are no longer body mode
				std::set<std::string> bodyGroups;
				for (auto& g : act->groups) {
					if (g.blend == kBody) {
						bodyGroups.insert(g.name);
					}
				}
				for (auto& [key, groups] : g_body) {
					std::erase_if(groups, [&](auto& kv) { return !bodyGroups.count(kv.first); });
				}
				std::erase_if(g_body, [](auto& kv) { return kv.second.empty(); });
				g_stats.bodyMeasured = measured;
				bodyText = BodyToIni();
			}
			WriteUserFile(kBodyIni, bodyText);
			Apply::Request(0.0f);

			int changed = 0;
			std::vector<RE::Actor*> changedActors;
			for (auto id : a_ids) {
				auto actor = RE::TESForm::LookupByID<RE::Actor>(id);
				if (!actor) {
					continue;
				}
				const auto key = Game::KeyFor(actor);
				if (Flatten(EffectiveWith(*act, actor)) != a_before[key]) {
					++changed;
					changedActors.push_back(actor);
				}
			}
			for (auto* a : changedActors) {
				Notify::ReportPresets(a, "Quick distribute");
			}
			const auto line = std::format("{} {}: {} character(s) checked, {} body step(s) measured, {} changed", Now(), a_reason, a_ids.size(), measured, changed);
			{
				std::lock_guard l(g_lock);
				g_stats.lastRun = line;
			}
			Log::Info("Quick distribute: " + line);
			Backup::Request(Backup::Trigger::Distribute, "Quick distribute");
			Notify::SendGlobal(Notify::Type::Distribute, std::format("NBCPP: Quick distribute - {} characters, {} changed", a_ids.size(), changed));
		}

		void ScheduleInterval()
		{
			Settings s;
			{
				std::lock_guard l(g_lock);
				s = g_edit;
			}
			if (!s.intervalOn) {
				return;
			}
			Scheduler::Schedule("dist:auto", s.intervalSeconds, []() {
				Settings cur;
				{
					std::lock_guard l(g_lock);
					cur = g_edit;
				}
				if (!cur.intervalOn) {
					return;
				}
				if (Config().enabled && cur.enabled) {
					DistributeNow("interval");
				} else {
					ScheduleInterval();
				}
			});
		}
	}

	// ====================================================================== pure helpers

	const char* WhoName(int a_who)
	{
		static const char* names[kWhoCount] = { "Everyone", "Females", "Males", "Named NPCs (unique)", "Current followers", "Player", "Race", "Custom (filters below)" };
		return a_who >= 0 && a_who < kWhoCount ? names[a_who] : "?";
	}

	std::string Group::Conditions() const
	{
		Rule r;
		r.name = name;
		r.source = "Quick distribute";
		r.sex = sex;
		r.races = races;
		r.factions = factions;
		r.keywords = keywords;
		r.futa = futa;
		switch (who) {
		case kFemales:
			if (sex == "male") {
				return {};
			}
			r.sex = "female";
			break;
		case kMales:
			if (sex == "female") {
				return {};
			}
			r.sex = "male";
			break;
		case kNamed:
			r.unique = true;
			break;
		case kFollowers:
			r.follower = true;
			break;
		case kPlayer:
			r.player = true;
			break;
		case kRace:
			if (races.empty()) {
				return {};  // "Race" without a race matches nobody (not everybody)
			}
			break;
		default:
			break;
		}
		if (who != kPlayer && !includePlayer) {
			r.player = false;
		}
		auto c = r.NativeConditions();
		return c == kNeverCondition ? std::string{} : c;
	}

	bool Group::HasPresets() const
	{
		for (auto& [r, p] : regions) {
			if (!p.low.empty() || !p.high.empty()) {
				return true;
			}
		}
		return false;
	}

	Value BlendWeight(const std::optional<Value>& a_low, const std::optional<Value>& a_high, std::optional<Value> a_base)
	{
		const Value lo = a_low ? *a_low : a_base ? *a_base : a_high ? *a_high : Value{};
		const Value hi = a_high ? *a_high : a_base ? *a_base : lo;
		return { hi.w100, lo.w0 };  // CBPC: weight 100 = high end, weight 0 = low end
	}

	Value BlendBody(const std::optional<Value>& a_low, const std::optional<Value>& a_high, std::optional<Value> a_base, float a_t)
	{
		const float t = std::clamp(a_t, 0.0f, 1.0f);
		const Value lo = a_low ? *a_low : a_base ? *a_base : a_high ? *a_high : Value{};
		const Value hi = a_high ? *a_high : a_base ? *a_base : lo;
		return { lo.w100 + (hi.w100 - lo.w100) * t, lo.w0 + (hi.w0 - lo.w0) * t };
	}

	int StepFor(float a_t, int a_steps)
	{
		const int n = std::clamp(a_steps, 2, 20);
		if (!std::isfinite(a_t)) {
			return 0;
		}
		return std::clamp(static_cast<int>(std::lround(std::clamp(a_t, 0.0f, 1.0f) * static_cast<float>(n - 1))), 0, n - 1);
	}

	std::string ToIni(const Settings& s)
	{
		std::ostringstream o;
		o << "; " << kUserMarker << " - NBCPP Quick distribute (menu: Quick distribute). Survives updates.\n";
		o << "[Distribute]\nEnabled = " << Bool(s.enabled) << "\nOverRules = " << Bool(s.overRules) << "\nHotkey = " << s.hotkey << "\nIntervalOn = " << Bool(s.intervalOn)
		  << "\nIntervalSeconds = " << Util::FormatFloat(s.intervalSeconds) << "\nMeasureWait = " << Util::FormatFloat(s.measureWait) << "\nOnlyNearby = " << Bool(s.onlyNearby) << "\n";
		int i = 0;
		for (auto& g : s.groups) {
			o << "\n[Group" << ++i << "]\nName = " << g.name << "\nEnabled = " << Bool(g.enabled) << "\nPriority = " << g.priority << "\nWho = " << kWhoKeys[std::clamp(g.who, 0, kWhoCount - 1)]
			  << "\nIncludePlayer = " << Bool(g.includePlayer) << "\nSex = " << g.sex << "\nRaces = " << Join(g.races) << "\nFactions = " << Join(g.factions)
			  << "\nKeywords = " << Join(g.keywords) << "\nFuta = " << (g.futa == 1 ? "Only" : g.futa == 2 ? "Exclude" : "Any") << "\nBlend = " << (g.blend == kBody ? "Body" : "Weight") << "\nSteps = " << g.steps << "\n";
			for (auto& [region, p] : g.regions) {
				o << "Region." << region << " = " << p.low << " | " << p.high << "\n";
			}
		}
		return o.str();
	}

	Settings FromIniText(const std::string& a_text)
	{
		Settings s;
		std::istringstream in(a_text);
		std::string line, section;
		Group* g = nullptr;
		auto f = [](const std::string& v, float d) {
			float x{};
			return Util::ParseFloat(Util::Trim(v), x) && std::isfinite(x) ? x : d;
		};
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
				g = nullptr;
				if (Util::IStartsWith(section, "Group")) {
					s.groups.emplace_back();
					s.groups.back().name = section;
					g = &s.groups.back();
				}
				continue;
			}
			const auto eq = t.find('=');
			if (eq == std::string::npos) {
				continue;
			}
			const auto k = Util::Trim(t.substr(0, eq));
			const auto v = Util::Trim(t.substr(eq + 1));
			if (Util::IEquals(section, "Distribute")) {
				if (Util::IEquals(k, "Enabled")) s.enabled = Util::ParseBool(v, true);
				else if (Util::IEquals(k, "OverRules")) s.overRules = Util::ParseBool(v, true);
				else if (Util::IEquals(k, "Hotkey")) s.hotkey = static_cast<std::uint32_t>(std::clamp(f(v, 0), 0.0f, 255.0f));
				else if (Util::IEquals(k, "IntervalOn")) s.intervalOn = Util::ParseBool(v, false);
				else if (Util::IEquals(k, "IntervalSeconds")) s.intervalSeconds = f(v, 120);
				else if (Util::IEquals(k, "MeasureWait")) s.measureWait = f(v, 3);
				else if (Util::IEquals(k, "OnlyNearby")) s.onlyNearby = Util::ParseBool(v, true);
			} else if (g) {
				if (Util::IEquals(k, "Name")) g->name = v;
				else if (Util::IEquals(k, "Enabled")) g->enabled = Util::ParseBool(v, true);
				else if (Util::IEquals(k, "Priority")) g->priority = static_cast<int>(f(v, 0));
				else if (Util::IEquals(k, "Who")) {
					for (int w = 0; w < kWhoCount; ++w) {
						if (Util::IEquals(v, kWhoKeys[w])) {
							g->who = w;
						}
					}
				} else if (Util::IEquals(k, "IncludePlayer")) g->includePlayer = Util::ParseBool(v, false);
				else if (Util::IEquals(k, "Sex")) g->sex = Util::IEquals(v, "female") ? "female" : Util::IEquals(v, "male") ? "male" : "";
				else if (Util::IEquals(k, "Races")) g->races = List(v);
				else if (Util::IEquals(k, "Factions")) g->factions = List(v);
				else if (Util::IEquals(k, "Keywords")) g->keywords = List(v);
				else if (Util::IEquals(k, "Futa")) g->futa = Util::IEquals(v, "Only") ? 1 : Util::IEquals(v, "Exclude") ? 2 : 0;
				else if (Util::IEquals(k, "Blend")) g->blend = Util::IEquals(v, "Body") ? kBody : kWeight;
				else if (Util::IEquals(k, "Steps")) g->steps = static_cast<int>(f(v, 5));
				else if (Util::IStartsWith(k, "Region.")) {
					const auto region = Util::Trim(k.substr(7));
					const auto bar = v.find('|');
					RegionPair p;
					p.low = Util::Trim(bar == std::string::npos ? v : v.substr(0, bar));
					p.high = bar == std::string::npos ? p.low : Util::Trim(v.substr(bar + 1));
					if (!region.empty()) {
						g->regions[region] = p;
					}
				}
			}
		}
		Normalize(s);
		return s;
	}

	// ====================================================================== public

	Settings Get()
	{
		std::lock_guard l(g_lock);
		return g_edit;
	}

	void Set(const Settings& a_settings)
	{
		Settings s = a_settings;
		Normalize(s);
		bool intervalChanged = false;
		{
			std::lock_guard l(g_lock);
			intervalChanged = s.intervalOn != g_edit.intervalOn || s.intervalSeconds != g_edit.intervalSeconds;
			g_edit = s;
			g_hotkey = s.hotkey;
		}
		Scheduler::Schedule("dist:save", 1.0f, []() {
			std::string text;
			{
				std::lock_guard l(g_lock);
				text = ToIni(g_edit);
			}
			WriteUserFile(kEditIni, text);
			Backup::Request(Backup::Trigger::Settings, "Quick distribute settings");
		});
		if (intervalChanged) {
			ScheduleInterval();
		}
	}

	std::uint32_t Hotkey()
	{
		return g_hotkey.load();
	}

	Settings Active()
	{
		std::lock_guard l(g_lock);
		return *g_active;
	}

	bool PendingChanges()
	{
		std::lock_guard l(g_lock);
		return ToIni(g_edit) != ToIni(*g_active);
	}

	void Init()
	{
		NBCPP_TRY_BEGIN
		Settings edit = Defaults();
		const bool hadEdit = ReadSettings(kEditIni, edit);
		Settings active;
		active.enabled = false;  // nothing in the game until the first "Distribute now"
		ReadSettings(kActiveIni, active);
		{
			std::lock_guard l(g_lock);
			g_edit = edit;
			g_hotkey = edit.hotkey;
			g_active = std::make_shared<const Settings>(active);
		}
		LoadBody();
		if (!hadEdit) {
			WriteUserFile(kEditIni, ToIni(edit));
		}
		g_loaded = true;
		ScheduleInterval();
		Log::Info(Status());
		NBCPP_TRY_END("Distribute::Init")
	}

	void OnGameLoaded()
	{
		std::lock_guard l(g_lock);
		std::erase_if(g_body, [](auto& kv) { return Store::IsRuntimeKey(kv.first); });
	}

	std::string DistributeNow(const std::string& a_reason)
	{
		std::string msg;
		NBCPP_TRY_BEGIN
		if (!Config().enabled) {
			return "NBCPP is off (Dashboard) - nothing distributed.";
		}
		auto actors = LoadedActors();
		std::shared_ptr<const Settings> before;
		std::shared_ptr<const Settings> after;
		std::string activeText;
		{
			std::lock_guard l(g_lock);
			before = g_active;
			after = std::make_shared<const Settings>(g_edit);
		}
		std::map<std::string, std::string> beforeMap;
		std::vector<RE::FormID> ids;
		for (auto* a : actors) {
			beforeMap[Game::KeyFor(a)] = Flatten(EffectiveWith(*before, a));
			ids.push_back(a->GetFormID());
		}
		{
			std::lock_guard l(g_lock);
			g_active = after;
			activeText = ToIni(*after);
			++g_stats.runs;
		}
		WriteUserFile(kActiveIni, activeText);

		// body mode: measure first (on the worker thread), then write once
		bool body = false;
		if (after->enabled) {
			for (auto* g : Ordered(*after)) {
				body |= g->blend == kBody;
			}
		}
		std::vector<RE::FormID> wantedIds;
		if (body) {
			int n = 0;
			const int maxN = Perf::Get().maxActors;
			for (auto* a : actors) {
				if (maxN > 0 && n >= maxN) {
					break;  // Performance: nearest N characters (the list is sorted by distance)
				}
				bool wanted = false;
				for (auto* g : Ordered(*after)) {
					if (g->blend == kBody && Matches(*g, a)) {
						wanted = true;
						break;
					}
				}
				if (wanted) {
					Shape::MeasureNow(a);
					wantedIds.push_back(a->GetFormID());
					++n;
				}
			}
			const float wait = after->measureWait;
			Scheduler::Schedule("dist:finish", wait, [ids, wantedIds, beforeMap, a_reason]() { FinishBody(ids, wantedIds, beforeMap, a_reason, 0); });
			msg = std::format("Quick distribute: measuring {} character(s), files are written in {:.0f} s (one CBPC reload).", n, wait);
		} else {
			Scheduler::Schedule("dist:finish", 0.2f, [ids, wantedIds, beforeMap, a_reason]() { FinishBody(ids, wantedIds, beforeMap, a_reason, 0); });
			msg = after->enabled ? "Quick distribute: writing files (one CBPC reload when something changed)." : "Quick distribute is off: its files are removed.";
		}
		ScheduleInterval();
		NBCPP_TRY_END("Distribute::DistributeNow")
		if (msg.empty()) {
			msg = "Quick distribute failed - see NBCPP.log";
		}
		return msg;
	}

	std::string Clear()
	{
		Settings off;
		off.enabled = false;
		{
			std::lock_guard l(g_lock);
			auto cur = *g_active;
			off.groups = cur.groups;
			g_active = std::make_shared<const Settings>(off);
		}
		WriteUserFile(kActiveIni, ToIni(off));
		Apply::Request(0.0f);
		Notify::SendGlobal(Notify::Type::Distribute, "NBCPP: Quick distribute removed from the game");
		return "Quick distribute removed from the game (your groups are kept). Press Distribute now to use them again.";
	}

	void SetEnabled(bool a_on)
	{
		std::string activeText;
		{
			std::lock_guard l(g_lock);
			g_edit.enabled = a_on;
			auto act = *g_active;
			act.enabled = a_on && !act.groups.empty();
			g_active = std::make_shared<const Settings>(act);
			activeText = ToIni(act);
		}
		Set(Get());
		WriteUserFile(kActiveIni, activeText);
		Apply::Request(0.2f);
	}

	Preview MakePreview()
	{
		Preview p;
		NBCPP_TRY_BEGIN
		std::shared_ptr<const Settings> act;
		Settings edit;
		{
			std::lock_guard l(g_lock);
			act = g_active;
			edit = g_edit;
		}
		for (auto* a : LoadedActors()) {
			++p.loaded;
			auto now = EffectiveWith(*act, a);
			auto next = EffectiveWith(edit, a);
			bool gets = false;
			std::string example;
			std::set<std::string> groupsWon;
			for (auto& [region, e] : next) {
				if (e.source.starts_with("Quick distribute")) {
					gets = true;
					const auto gname = e.source.substr(18, e.source.size() > 19 ? e.source.size() - 19 : 0);
					groupsWon.insert(gname);
					if (example.empty()) {
						example = std::format("{}: {} {} ({})", Game::NameFor(a), region, e.preset, gname);
					}
				}
			}
			for (auto& gname : groupsWon) {
				++p.perGroup[gname];
			}
			p.get += gets ? 1 : 0;
			if (Flatten(now) != Flatten(next)) {
				++p.change;
			}
			if (!example.empty() && p.examples.size() < 8) {
				p.examples.push_back(example);
			}
		}
		NBCPP_TRY_END("Distribute::MakePreview")
		return p;
	}

	std::map<std::string, std::map<std::string, std::map<std::string, BodyStep>>> BodySteps()
	{
		std::lock_guard l(g_lock);
		return g_body;
	}

	const Group* WinnerFor(const Settings& a_set, RE::Actor* a_actor, const std::string& a_region)
	{
		return Winner(a_set, a_actor, a_region);
	}

	std::map<std::string, Effective> EffectiveFor(RE::Actor* a_actor)
	{
		std::shared_ptr<const Settings> act;
		{
			std::lock_guard l(g_lock);
			act = g_active;
		}
		return EffectiveWith(*act, a_actor);
	}

	void AdjustSmp(RE::Actor* a_actor, const std::map<std::string, std::string>& a_sources, std::map<std::string, SmpTuning>& a_params)
	{
		if (!a_actor) {
			return;
		}
		std::shared_ptr<const Settings> act;
		{
			std::lock_guard l(g_lock);
			act = g_active;
		}
		if (!act->enabled) {
			return;
		}
		auto& lib = PresetLibrary::Get();
		const auto key = Game::KeyFor(a_actor);
		for (auto& region : RegionsOf(*act)) {
			auto* g = Winner(*act, a_actor, region);
			if (!g) {
				continue;
			}
			auto src = a_sources.find(region);
			if (src != a_sources.end() && (src->second == "NPC assignment" || !act->overRules)) {
				continue;
			}
			const auto& pair = g->regions.at(region);
			const auto* lo = pair.low.empty() ? nullptr : lib.Find(region, pair.low);
			const auto* hi = pair.high.empty() ? nullptr : lib.Find(region, pair.high);
			float t = ActorWeight(a_actor);
			if (g->blend == kBody) {
				if (auto st = StepOf(key, g->name, region)) {
					t = st->T();
				}
			}
			auto tuning = Shape::LerpSmp(lo ? lo->Smp() : SmpTuning{}, hi ? hi->Smp() : SmpTuning{}, t);
			if (tuning.IsNeutral()) {
				a_params.erase(region);
			} else {
				a_params[region] = std::move(tuning);
			}
		}
	}

	Stats GetStats()
	{
		std::lock_guard l(g_lock);
		return g_stats;
	}

	std::string Status()
	{
		std::lock_guard l(g_lock);
		int on = 0;
		for (auto& g : g_active->groups) {
			on += g.enabled && g.HasPresets() ? 1 : 0;
		}
		std::string s = !g_active->enabled ? "Quick distribute: not active in the game" : std::format("Quick distribute: {} group(s) active", on);
		if (ToIni(g_edit) != ToIni(*g_active)) {
			s += " - edited settings not distributed yet";
		}
		if (!g_stats.lastRun.empty()) {
			s += " | last: " + g_stats.lastRun;
		}
		return s;
	}
}
