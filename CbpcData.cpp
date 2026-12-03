#include "CbpcData.h"
#include "Resolve.h"
#include "Config.h"
#include "Log.h"
#include "Util.h"

namespace NBCPP
{
	namespace
	{
		bool HasExt(const std::string& lower)
		{
			return lower.ends_with(".txt") || lower.ends_with(".ini");
		}

		RE::TESForm* ParseForm(const std::string& a_arg)
		{
			auto arg = Util::Trim(a_arg);
			auto bar = arg.find('|');
			if (bar == std::string::npos) {
				std::uint32_t id = 0;
				auto [p, ec] = std::from_chars(arg.data(), arg.data() + arg.size(), id, 16);
				return ec == std::errc{} ? RE::TESForm::LookupByID(id) : nullptr;
			}
			std::uint32_t local = 0;
			auto idStr = Util::Trim(arg.substr(bar + 1));
			auto [p, ec] = std::from_chars(idStr.data(), idStr.data() + idStr.size(), local, 16);
			if (ec != std::errc{}) {
				return nullptr;
			}
			auto dh = RE::TESDataHandler::GetSingleton();
			return dh ? dh->LookupForm(local & 0xFFFFFF, Util::Trim(arg.substr(0, bar))) : nullptr;
		}

		Tri FromBool(bool b) { return b ? Tri::True : Tri::False; }

		Tri EvalItem(const CondItem& c, RE::Actor* a, std::string* unknown)
		{
			auto base = a->GetActorBase();
			auto race = a->GetRace();
			Tri r = Tri::Unknown;
			const auto& t = c.type;
			if (t == "IsFemale") {
				r = base ? FromBool(base->IsFemale()) : Tri::Unknown;
			} else if (t == "IsMale") {
				r = base ? FromBool(!base->IsFemale()) : Tri::Unknown;
			} else if (t == "IsPlayer") {
				r = FromBool(a == RE::PlayerCharacter::GetSingleton());
			} else if (t == "IsPlayerTeammate") {
				r = FromBool(a->IsPlayerTeammate());
			} else if (t == "IsUnique") {
				r = base ? FromBool(base->IsUnique()) : Tri::Unknown;
			} else if (t == "ActorFormId") {
				auto f = ParseForm(c.arg);
				r = f ? FromBool(f->GetFormID() == a->GetFormID()) : Tri::False;
			} else if (t == "IsActorBase") {
				auto f = ParseForm(c.arg);
				r = (f && base) ? FromBool(f->GetFormID() == base->GetFormID()) : Tri::False;
			} else if (t == "IsRaceFormId") {
				auto f = ParseForm(c.arg);
				r = (f && race) ? FromBool(f->GetFormID() == race->GetFormID()) : Tri::False;
			} else if (t == "IsRaceName") {
				r = race ? FromBool(std::string(race->GetFullName()) == c.arg) : Tri::False;
			} else if (t == "ActorName") {
				std::string name = a == RE::PlayerCharacter::GetSingleton() ? "Player" : std::string(a->GetName() ? a->GetName() : "");
				r = FromBool(name == c.arg);
			} else if (t == "IsInFaction") {
				auto f = ParseForm(c.arg);
				auto fac = f ? f->As<RE::TESFaction>() : nullptr;
				r = fac ? FromBool(a->IsInFaction(fac)) : Tri::False;
			} else if (t == "HasKeywordId" || t == "RaceHasKeywordId") {
				auto f = ParseForm(c.arg);
				auto kw = f ? f->As<RE::BGSKeyword>() : nullptr;
				if (!kw) {
					r = Tri::False;
				} else if (t == "HasKeywordId") {
					r = FromBool((base && base->HasKeyword(kw)) || (race && race->HasKeyword(kw)));
				} else {
					r = FromBool(race && race->HasKeyword(kw));
				}
			} else if (t == "HasKeywordName") {
				r = FromBool((base && base->HasKeywordString(c.arg)) || (race && race->HasKeywordString(c.arg)));
			} else if (t == "RaceHasKeywordName") {
				r = FromBool(race && race->HasKeywordString(c.arg));
			} else if (t == "IsVoiceType") {
				auto f = ParseForm(c.arg);
				r = (f && base && base->voiceType) ? FromBool(base->voiceType->GetFormID() == f->GetFormID()) : Tri::False;
			} else if (t == "IsCombatStyle") {
				auto f = ParseForm(c.arg);
				r = (f && base && base->combatStyle) ? FromBool(base->combatStyle->GetFormID() == f->GetFormID()) : Tri::False;
			} else if (t == "IsClass") {
				auto f = ParseForm(c.arg);
				r = (f && base && base->npcClass) ? FromBool(base->npcClass->GetFormID() == f->GetFormID()) : Tri::False;
			} else if (unknown) {
				*unknown = t;
			}
			if (c.negate && r != Tri::Unknown) {
				r = r == Tri::True ? Tri::False : Tri::True;
			}
			return r;
		}
	}

	CbpcData& CbpcData::Get()
	{
		static CbpcData instance;
		return instance;
	}

	void CbpcData::Scan()
	{
		map.clear();
		bounce.clear();
		collision.clear();
		base.clear();
		knownAliases.clear();
		masterFiles = 0;

		std::error_code ec;
		std::vector<std::filesystem::path> masters, bounces, collisions;
		for (std::filesystem::directory_iterator it(kPluginDir, ec), end; !ec && it != end; it.increment(ec)) {
			std::error_code ec2;
			if (!it->is_regular_file(ec2)) {
				continue;
			}
			auto lower = Util::Lower(it->path().filename().string());
			if (!HasExt(lower)) {
				continue;
			}
			if (lower.rfind("cbpcmasterconfig", 0) == 0) {
				masters.push_back(it->path());
			} else if (lower.rfind("cbpconfig_nbcpp_", 0) == 0 || lower.rfind("cbpcollisionconfig_nbcpp_", 0) == 0) {
				continue;  // our own files
			} else if (lower.rfind("cbpconfig", 0) == 0) {
				bounces.push_back(it->path());
			} else if (lower.rfind("cbpcollisionconfig", 0) == 0) {
				collisions.push_back(it->path());
			}
		}
		if (ec) {
			Log::Issue(Log::Code::E015_DirectoryError, "scanning " + kPluginDir.string() + ": " + ec.message());
		}
		auto byName = [](const std::filesystem::path& a, const std::filesystem::path& b) {
			return Util::Lower(a.filename().string()) < Util::Lower(b.filename().string());
		};
		std::sort(bounces.begin(), bounces.end(), byName);
		std::sort(collisions.begin(), collisions.end(), byName);
		// CBPC reads CBPCMasterConfig.txt first, then the extra ones
		std::sort(masters.begin(), masters.end(), [&](const auto& a, const auto& b) {
			auto la = Util::Lower(a.filename().string());
			auto lb = Util::Lower(b.filename().string());
			bool ma = la == "cbpcmasterconfig.txt";
			bool mb = lb == "cbpcmasterconfig.txt";
			return ma != mb ? ma : la < lb;
		});

		std::string text;
		for (auto& p : masters) {
			if (!Util::ReadText(p, text)) {
				continue;
			}
			++masterFiles;
			auto lines = Cbpc::ParseMasterConfig(text, p.filename().string());
			for (auto& l : lines) {
				knownAliases.insert(l.alias);
				map.push_back(std::move(l));
			}
		}
		for (auto& p : bounces) {
			if (!Util::ReadText(p, text)) {
				continue;
			}
			auto bf = Cbpc::ParseBounceConfig(text, p.filename().string());
			if (bf.ours) {
				continue;
			}
			if (!bf.conditional) {
				for (auto& [alias, params] : bf.values) {
					if (alias == "Tuning") {
						continue;
					}
					knownAliases.insert(alias);
					for (auto& [param, v] : params) {
						base[alias][param] = v;
					}
				}
			}
			bounce.push_back(std::move(bf));
		}
		// what CBPC itself does: every mapped alias starts with CBPC's defaults, shorthands fill the explicit values
		std::set<std::string> mapped;
		for (auto& l : map) {
			mapped.insert(l.alias);
		}
		for (auto& alias : mapped) {
			auto& params = base[alias];
			Resolve::AddCbpcDefaults(params);
			Resolve::ResolveGenericParams(params);
		}
		for (auto& p : collisions) {
			if (!Util::ReadText(p, text)) {
				continue;
			}
			auto cf = Cbpc::ParseCollisionConfig(text, p.filename().string());
			if (cf.ours) {
				continue;
			}
			cf.path = p;
			collision.push_back(std::move(cf));
		}
		Log::Info(std::format("CBPC scan: {} master configs ({} map lines), {} bounce configs, {} collision configs, {} aliases",
			masterFiles, map.size(), bounce.size(), collision.size(), knownAliases.size()));
	}

	std::optional<Value> CbpcData::BaseValue(const std::string& a_alias, const std::string& a_param) const
	{
		auto it = base.find(a_alias);
		if (it == base.end()) {
			return std::nullopt;
		}
		if (auto p = it->second.find(a_param); p != it->second.end()) {
			return p->second;
		}
		// CBPC accepts "stiffness" for stiffnessX/Y/Z and "dampingRot" for dampingXRot etc.
		for (const char* axis : { "X", "Y", "Z" }) {
			auto pos = a_param.find(axis);
			if (pos != std::string::npos && pos > 0) {
				auto candidate = a_param.substr(0, pos) + a_param.substr(pos + 1);
				if (auto p2 = it->second.find(candidate); p2 != it->second.end()) {
					return p2->second;
				}
			}
		}
		return std::nullopt;
	}

	std::vector<std::string> CbpcData::BaseParams(const std::string& a_alias) const
	{
		std::vector<std::string> out;
		if (auto it = base.find(a_alias); it != base.end()) {
			for (auto& [p, _] : it->second) {
				out.push_back(p);
			}
		}
		return out;
	}

	std::vector<std::string> CbpcData::AliasesForRegion(const std::string& a_region) const
	{
		std::vector<std::string> out;
		const auto& cfg = Config();
		for (auto& a : knownAliases) {
			auto r = cfg.RegionForAlias(a);
			if (r && Util::IEquals(r->name, a_region)) {
				out.push_back(a);
			}
		}
		if (out.empty()) {
			if (auto r = cfg.FindRegion(a_region)) {
				out = r->cbpcAliases;
			}
		}
		return out;
	}

	std::vector<std::string> CbpcData::NodesForAlias(const std::string& a_alias) const
	{
		std::vector<std::string> out;
		for (auto& m : map) {
			if (m.alias == a_alias && std::find(out.begin(), out.end(), m.node) == out.end()) {
				out.push_back(m.node);
			}
		}
		return out;
	}

	std::vector<std::string> CbpcData::CollisionNodesForRegion(const std::string& a_region) const
	{
		std::set<std::string> nodes;
		const auto& cfg = Config();
		for (auto& c : collision) {
			for (auto& n : c.nodes) {
				auto r = cfg.RegionForCollisionNode(n);
				if (r && Util::IEquals(r->name, a_region)) {
					nodes.insert(n);
				}
			}
		}
		return { nodes.begin(), nodes.end() };
	}

	const Cbpc::CollisionFile* CbpcData::FindCollision(const std::string& a_file) const
	{
		for (auto& c : collision) {
			if (Util::IEquals(c.file, a_file)) {
				return &c;
			}
		}
		return nullptr;
	}

	Tri Evaluate(const Conditions& a_cond, RE::Actor* a_actor, std::string* a_unknown)
	{
		if (!a_actor) {
			return Tri::Unknown;
		}
		if (a_cond.Empty()) {
			return Tri::True;
		}
		bool anyUnknown = false;
		for (auto& group : a_cond.andGroups) {
			bool groupTrue = false;
			bool groupUnknown = false;
			for (auto& item : group) {
				auto r = EvalItem(item, a_actor, a_unknown);
				if (r == Tri::True) {
					groupTrue = true;
					break;
				}
				if (r == Tri::Unknown) {
					groupUnknown = true;
				}
			}
			if (!groupTrue) {
				if (!groupUnknown) {
					return Tri::False;
				}
				anyUnknown = true;
			}
		}
		return anyUnknown ? Tri::Unknown : Tri::True;
	}

	const Cbpc::CollisionFile* CollisionSourceFor(RE::Actor* a_actor)
	{
		auto& data = CbpcData::Get();
		const Cbpc::CollisionFile* best = nullptr;
		const Cbpc::CollisionFile* baseFile = nullptr;
		for (auto& c : data.collision) {
			if (c.isBase) {
				baseFile = &c;
				continue;
			}
			if (Evaluate(c.cond, a_actor) != Tri::True) {
				continue;
			}
			// CBPC: higher priority first, then more AND conditions
			if (!best || c.priority > best->priority || (c.priority == best->priority && c.cond.AndCount() > best->cond.AndCount())) {
				best = &c;
			}
		}
		return best ? best : baseFile;
	}
}
