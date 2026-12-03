#include "Resolve.h"
#include "Util.h"

namespace NBCPP::Resolve
{
	bool ParseNum(const std::string& a_token, Num& a_out)
	{
		auto t = Util::Trim(a_token);
		if (t.empty()) {
			return false;
		}
		float v{};
		if (t[0] == 'x' || t[0] == 'X') {
			if (!Util::ParseFloat(t.substr(1), v)) {
				return false;
			}
			a_out = { Mode::Factor, v };
			return true;
		}
		if (t.size() > 2 && (t.compare(0, 2, "+=") == 0 || t.compare(0, 2, "-=") == 0)) {
			if (!Util::ParseFloat(t.substr(2), v)) {
				return false;
			}
			a_out = { Mode::Relative, t[0] == '-' ? -v : v };
			return true;
		}
		if (!Util::ParseFloat(t, v)) {
			return false;
		}
		a_out = { Mode::Absolute, v };
		return true;
	}

	std::string FormatNum(const Num& a_num)
	{
		switch (a_num.mode) {
		case Mode::Factor:
			return "x" + Util::FormatFloat(a_num.v);
		case Mode::Relative:
			return (a_num.v < 0.0f ? "-=" : "+=") + Util::FormatFloat(std::fabs(a_num.v));
		default:
			return Util::FormatFloat(a_num.v);
		}
	}

	bool ParseEntry(const std::string& a_text, Entry& a_out)
	{
		auto toks = Util::SplitWs(a_text);
		if (toks.empty() || toks.size() > 2) {
			return false;
		}
		Entry e;
		if (!ParseNum(toks[0], e.w100)) {
			return false;
		}
		e.w0 = e.w100;
		if (toks.size() == 2 && !ParseNum(toks[1], e.w0)) {
			return false;
		}
		a_out = e;
		return true;
	}

	std::string FormatEntry(const Entry& a_entry)
	{
		return FormatNum(a_entry.w100) + " " + FormatNum(a_entry.w0);
	}

	bool Apply(const Num& a_num, std::optional<float> a_base, float& a_out)
	{
		switch (a_num.mode) {
		case Mode::Absolute:
			a_out = a_num.v;
			return true;
		case Mode::Relative:
			if (!a_base) {
				return false;
			}
			a_out = *a_base + a_num.v;
			return true;
		case Mode::Factor:
			if (!a_base) {
				return false;
			}
			a_out = *a_base * a_num.v;
			return true;
		}
		return false;
	}

	namespace
	{
		bool IsSide(char c) { return c == 'L' || c == 'R'; }

		struct Sel
		{
			int chain{ -1 };  // -1 = any
			char side{ 0 };
		};

		bool ParseSel(const std::string& key, Sel& out)
		{
			if (key.empty() || key[0] != '*') {
				return false;
			}
			std::size_t i = 1;
			std::string digits;
			while (i < key.size() && std::isdigit(static_cast<unsigned char>(key[i]))) {
				digits.push_back(key[i++]);
			}
			if (i < key.size()) {
				if (!IsSide(key[i]) || i + 1 != key.size()) {
					return false;
				}
				out.side = key[i];
			}
			out.chain = digits.empty() ? -1 : std::stoi(digits);
			return true;
		}
	}

	bool IsSelector(const std::string& a_key)
	{
		Sel s;
		return ParseSel(a_key, s);
	}

	char SideOf(const std::string& a_name)
	{
		const auto n = Util::Trim(a_name);
		if (n.size() >= 2) {
			char last = n.back();
			char prev = n[n.size() - 2];
			if (IsSide(last) && (std::isdigit(static_cast<unsigned char>(prev)) || prev == '*')) {
				return last;
			}
			if (IsSide(n[0]) && std::isupper(static_cast<unsigned char>(n[1]))) {
				return n[0];
			}
		}
		if (n.size() >= 2 && IsSide(n[0]) && n[1] == ' ') {
			return n[0];
		}
		if (n.find(" L ") != std::string::npos) {
			return 'L';
		}
		if (n.find(" R ") != std::string::npos) {
			return 'R';
		}
		return 0;
	}

	int ChainIndex(const std::string& a_name)
	{
		for (std::size_t i = 0; i < a_name.size(); ++i) {
			if (std::isdigit(static_cast<unsigned char>(a_name[i]))) {
				std::size_t j = i;
				while (j < a_name.size() && std::isdigit(static_cast<unsigned char>(a_name[j]))) {
					++j;
				}
				int v = 0;
				std::from_chars(a_name.data() + i, a_name.data() + j, v);
				return v;
			}
		}
		return 0;
	}

	bool MatchSelector(const std::string& a_selector, const std::string& a_alias)
	{
		Sel s;
		if (!ParseSel(a_selector, s)) {
			return false;
		}
		if (s.side && SideOf(a_alias) != s.side) {
			return false;
		}
		if (s.chain >= 0 && ChainIndex(a_alias) != s.chain) {
			return false;
		}
		return true;
	}

	int Specificity(const std::string& a_key)
	{
		Sel s;
		if (!ParseSel(a_key, s)) {
			return 10;  // exact alias name
		}
		return 1 + (s.chain >= 0 ? 2 : 0) + (s.side ? 1 : 0);
	}

	std::optional<float> KnownDefault(const std::string& a_param)
	{
		if (a_param == "amplitude" || a_param == "breastClothedAmplitude" || a_param == "breastLightArmoredAmplitude" || a_param == "breastHeavyArmoredAmplitude") {
			return 1.0f;
		}
		return std::nullopt;
	}

	namespace
	{
		float SimpleFactor(const SimpleParams& s, const std::string& p, int chain)
		{
			float f = 1.0f;
			if (p == "amplitude") {
				f *= s.bounce;
			} else if (p == "linearZ") {
				f *= s.upDown;
			} else if (p == "linearX") {
				f *= s.sideToSide;
			} else if (p == "linearY") {
				f *= s.frontBack;
			} else if (p.rfind("rotational", 0) == 0) {
				f *= s.rotation;
			} else if (p.rfind("stiffness", 0) == 0) {
				f *= s.stiffness;
			} else if (p.rfind("damping", 0) == 0) {
				f *= s.damping;
			} else if (p.find("offset") != std::string::npos && p.rfind("collision", 0) != 0 && p.find("default") == std::string::npos) {
				f *= s.range;
			} else if (p.find("spreadforce") != std::string::npos) {
				f *= s.spread;
			} else if (p == "breastClothedAmplitude") {
				f *= s.clothed;
			} else if (p == "breastLightArmoredAmplitude") {
				f *= s.lightArmor;
			} else if (p == "breastHeavyArmoredAmplitude") {
				f *= s.heavyArmor;
			}
			const bool motion = p == "linearX" || p == "linearY" || p == "linearZ" || p.rfind("rotational", 0) == 0;
			if (motion && chain >= 2) {
				f *= s.tipMovement;
			}
			return f;
		}

		struct DefaultValue
		{
			const char* name;
			float value;
		};

		// CBPC 1.8 config.cpp loadConfig(): values every mapped alias starts with.
		constexpr DefaultValue kCbpcDefaults[] = {
			{ "stiffness", 0 }, { "stiffnessX", 0 }, { "stiffnessY", 0 }, { "stiffnessZ", 0 },
			{ "stiffnessXRot", 0 }, { "stiffnessYRot", 0 }, { "stiffnessZRot", 0 },
			{ "stiffness2", 0 }, { "stiffness2X", 0 }, { "stiffness2Y", 0 }, { "stiffness2Z", 0 },
			{ "stiffness2XRot", 0 }, { "stiffness2YRot", 0 }, { "stiffness2ZRot", 0 },
			{ "damping", 0 }, { "dampingX", 0 }, { "dampingY", 0 }, { "dampingZ", 0 },
			{ "dampingXRot", 0 }, { "dampingYRot", 0 }, { "dampingZRot", 0 },
			{ "maxoffset", 0 }, { "Xmaxoffset", 5 }, { "Xminoffset", -5 }, { "Ymaxoffset", 5 }, { "Yminoffset", -5 },
			{ "Zmaxoffset", 5 }, { "Zminoffset", -5 }, { "XmaxoffsetRot", 0 }, { "XminoffsetRot", 0 },
			{ "YmaxoffsetRot", 0 }, { "YminoffsetRot", 0 }, { "ZmaxoffsetRot", 0 }, { "ZminoffsetRot", 0 },
			{ "Xdefaultoffset", 0 }, { "Ydefaultoffset", 0 }, { "Zdefaultoffset", 0 }, { "cogOffset", 0 },
			{ "gravityBias", 0 }, { "gravityCorrection", 0 }, { "timetick", 4 }, { "timetickRot", 0 },
			{ "linearX", 0 }, { "linearY", 0 }, { "linearZ", 0 }, { "rotationalX", 0 }, { "rotationalY", 0 }, { "rotationalZ", 0 },
			{ "linearXrotationX", 0 }, { "linearXrotationY", 1 }, { "linearXrotationZ", 0 },
			{ "linearYrotationX", 0 }, { "linearYrotationY", 0 }, { "linearYrotationZ", 1 },
			{ "linearZrotationX", 1 }, { "linearZrotationY", 0 }, { "linearZrotationZ", 0 },
			{ "timeStep", 1 }, { "timeStepRot", 0 },
			{ "linearXspreadforceY", 0 }, { "linearXspreadforceZ", 0 }, { "linearYspreadforceX", 0 },
			{ "linearYspreadforceZ", 0 }, { "linearZspreadforceX", 0 }, { "linearZspreadforceY", 0 },
			{ "rotationXspreadforceY", 0 }, { "rotationXspreadforceZ", 0 }, { "rotationYspreadforceX", 0 },
			{ "rotationYspreadforceZ", 0 }, { "rotationZspreadforceX", 0 }, { "rotationZspreadforceY", 0 },
			{ "forceMultipler", 1 }, { "gravityInvertedCorrection", 0 }, { "gravityInvertedCorrectionStart", 0 },
			{ "gravityInvertedCorrectionEnd", 0 }, { "breastClothedPushup", 0 }, { "breastLightArmoredPushup", 0 },
			{ "breastHeavyArmoredPushup", 0 }, { "breastClothedAmplitude", 1 }, { "breastLightArmoredAmplitude", 1 },
			{ "breastHeavyArmoredAmplitude", 1 }, { "collisionFriction", 0.8f }, { "collisionPenetration", 0 },
			{ "collisionMultipler", 1 }, { "collisionMultiplerRot", 1 }, { "collisionElastic", 1 },
			{ "collisionElasticConstraints", 1 }, { "collisionXmaxoffset", 100 }, { "collisionXminoffset", -100 },
			{ "collisionYmaxoffset", 100 }, { "collisionYminoffset", -100 }, { "collisionZmaxoffset", 100 },
			{ "collisionZminoffset", -100 }, { "amplitude", 1 },
		};

		float Get(const ParamMap& m, const std::string& k, bool w0)
		{
			auto it = m.find(k);
			return it == m.end() ? 0.0f : (w0 ? it->second.w0 : it->second.w100);
		}

		void Set(ParamMap& m, const std::string& k, bool w0, float v)
		{
			auto& e = m[k];
			(w0 ? e.w0 : e.w100) = v;
		}
	}

	bool IsGenericParam(const std::string& a_param)
	{
		return a_param == "stiffness" || a_param == "stiffness2" || a_param == "damping" || a_param == "maxoffset" || a_param == "rotational";
	}

	void AddCbpcDefaults(ParamMap& a_params)
	{
		for (auto& d : kCbpcDefaults) {
			a_params.try_emplace(d.name, Value{ d.value, d.value });
		}
	}

	void ResolveGenericParams(ParamMap& e)
	{
		for (bool w0 : { false, true }) {
			for (const std::string name : { "stiffness", "stiffness2" }) {
				const float value = Get(e, name, w0);
				for (const std::string suffix : { "", "Rot" }) {
					if (value >= 0.001f && Get(e, name + "X" + suffix, w0) < 0.001f && Get(e, name + "Y" + suffix, w0) < 0.001f && Get(e, name + "Z" + suffix, w0) < 0.001f) {
						for (const char* axis : { "X", "Y", "Z" }) {
							Set(e, name + axis + suffix, w0, value);
						}
					}
				}
			}
			const float damping = Get(e, "damping", w0);
			if (damping >= 0.001f && Get(e, "dampingX", w0) < 0.001f && Get(e, "dampingY", w0) < 0.001f && Get(e, "dampingZ", w0) < 0.001f) {
				for (const char* axis : { "X", "Y", "Z" }) {
					Set(e, std::string("damping") + axis, w0, damping);
				}
			}
			if (Get(e, "dampingXRot", w0) < 0.001f && Get(e, "dampingYRot", w0) < 0.001f && Get(e, "dampingZRot", w0) < 0.001f) {
				for (const char* axis : { "X", "Y", "Z" }) {
					Set(e, std::string("damping") + axis + "Rot", w0, Get(e, std::string("damping") + axis, w0));
				}
			}
			const float maxoffset = Get(e, "maxoffset", w0);
			if (maxoffset >= 0.01f) {
				for (const std::string axis : { "X", "Y", "Z" }) {
					Set(e, axis + "maxoffset", w0, maxoffset);
					Set(e, axis + "minoffset", w0, -maxoffset);
					Set(e, axis + "maxoffsetRot", w0, maxoffset);
					Set(e, axis + "minoffsetRot", w0, -maxoffset);
				}
			} else if (Get(e, "XmaxoffsetRot", w0) < 0.001f && Get(e, "XminoffsetRot", w0) < 0.001f && Get(e, "YmaxoffsetRot", w0) < 0.001f &&
					   Get(e, "YminoffsetRot", w0) < 0.001f && Get(e, "ZmaxoffsetRot", w0) < 0.001f && Get(e, "ZminoffsetRot", w0) < 0.001f) {
				Set(e, "XmaxoffsetRot", w0, Get(e, "Zmaxoffset", w0));
				Set(e, "XminoffsetRot", w0, Get(e, "Zminoffset", w0));
				Set(e, "YmaxoffsetRot", w0, Get(e, "Xmaxoffset", w0));
				Set(e, "YminoffsetRot", w0, Get(e, "Xminoffset", w0));
				Set(e, "ZmaxoffsetRot", w0, Get(e, "Ymaxoffset", w0));
				Set(e, "ZminoffsetRot", w0, Get(e, "Yminoffset", w0));
			}
			if (Get(e, "rotational", w0) >= 0.0001f) {
				Set(e, "rotationalX", w0, Get(e, "rotational", w0));
			}
		}
	}

	EntryMap ExpandGenericEntries(const EntryMap& a_entries)
	{
		EntryMap out;
		for (auto& [key, params] : a_entries) {
			auto& dst = out[key];
			// explicit first, so they win over the expansion
			for (auto& [p, e] : params) {
				if (!IsGenericParam(p)) {
					dst[p] = e;
				}
			}
			auto add = [&](const std::string& name, const Entry& e, bool negate) {
				Entry v = e;
				if (negate) {
					for (Num* n : { &v.w100, &v.w0 }) {
						if (n->mode != Mode::Factor) {
							n->v = -n->v;
						}
					}
				}
				dst.try_emplace(name, v);
			};
			for (auto& [p, e] : params) {
				if (p == "stiffness" || p == "stiffness2" || p == "damping") {
					for (const char* axis : { "X", "Y", "Z" }) {
						add(p + axis, e, false);
						add(p + axis + "Rot", e, false);
					}
				} else if (p == "maxoffset") {
					for (const std::string axis : { "X", "Y", "Z" }) {
						add(axis + "maxoffset", e, false);
						add(axis + "minoffset", e, true);
						add(axis + "maxoffsetRot", e, false);
						add(axis + "minoffsetRot", e, true);
					}
				} else if (p == "rotational") {
					add("rotationalX", e, false);
				}
			}
		}
		return out;
	}

	void ApplySimple(AliasMap& a_values, const SimpleParams& a_simple, const std::vector<std::string>& a_regionAliases,
		const BaseLookup& a_base, const BaseParams& a_baseParams)
	{
		if (a_simple.IsNeutral()) {
			return;
		}
		for (auto& alias : a_regionAliases) {
			std::set<std::string> params;
			for (auto& p : a_baseParams(alias)) {
				params.insert(p);
			}
			if (auto it = a_values.find(alias); it != a_values.end()) {
				for (auto& [p, _] : it->second) {
					params.insert(p);
				}
			}
			params.insert("amplitude");
			if (std::fabs(a_simple.clothed - 1.0f) > 1e-4f) params.insert("breastClothedAmplitude");
			if (std::fabs(a_simple.lightArmor - 1.0f) > 1e-4f) params.insert("breastLightArmoredAmplitude");
			if (std::fabs(a_simple.heavyArmor - 1.0f) > 1e-4f) params.insert("breastHeavyArmoredAmplitude");
			if (std::fabs(a_simple.sag) > 1e-6f) params.insert("gravityBias");
			if (std::fabs(a_simple.lift) > 1e-6f) params.insert("gravityCorrection");

			const int chain = ChainIndex(alias);
			for (auto& p : params) {
				if (IsGenericParam(p)) {
					continue;
				}
				const float f = SimpleFactor(a_simple, p, chain);
				float add = 0.0f;
				if (p == "gravityBias") {
					add = a_simple.sag;
				} else if (p == "gravityCorrection") {
					add = a_simple.lift;
				}
				if (std::fabs(f - 1.0f) < 1e-5f && std::fabs(add) < 1e-6f) {
					continue;
				}
				Value start;
				bool have = false;
				if (!a_simple.onNormal) {
					if (auto ai = a_values.find(alias); ai != a_values.end()) {
						if (auto pi = ai->second.find(p); pi != ai->second.end()) {
							start = pi->second;
							have = true;
						}
					}
				}
				if (!have) {
					if (auto base = a_base(alias, p)) {
						start = *base;
						have = true;
					} else if (auto d = KnownDefault(p)) {
						start = { *d, *d };
						have = true;
					}
				}
				if (!have) {
					continue;
				}
				a_values[alias][p] = { start.w100 * f + add, start.w0 * f + add };
			}
		}
	}

	Result ResolveCbpc(const EntryMap& a_rawEntries, const SimpleParams& a_simple,
		const std::vector<std::string>& a_regionAliases, const BaseLookup& a_base, const BaseParams& a_baseParams)
	{
		Result r;
		const EntryMap a_entries = ExpandGenericEntries(a_rawEntries);
		std::vector<std::string> aliases = a_regionAliases;
		for (auto& [key, _] : a_entries) {
			if (!IsSelector(key) && std::find(aliases.begin(), aliases.end(), key) == aliases.end()) {
				aliases.push_back(key);
			}
		}
		const std::set<std::string> regionSet(a_regionAliases.begin(), a_regionAliases.end());

		for (auto& alias : aliases) {
			// param -> (specificity, entry)
			std::map<std::string, std::pair<int, Entry>> chosen;
			for (auto& [key, params] : a_entries) {
				bool match = key == alias || (IsSelector(key) && regionSet.count(alias) && MatchSelector(key, alias));
				if (!match) {
					continue;
				}
				int spec = Specificity(key);
				for (auto& [param, entry] : params) {
					auto it = chosen.find(param);
					if (it == chosen.end() || spec >= it->second.first) {
						chosen[param] = { spec, entry };
					}
				}
			}
			for (auto& [param, se] : chosen) {
				auto base = a_base(alias, param);
				std::optional<float> b100 = base ? std::optional<float>(base->w100) : KnownDefault(param);
				std::optional<float> b0 = base ? std::optional<float>(base->w0) : KnownDefault(param);
				Value v;
				if (!Apply(se.second.w100, b100, v.w100) || !Apply(se.second.w0, b0, v.w0)) {
					r.skipped.push_back(alias + "." + param);
					continue;
				}
				r.values[alias][param] = v;
			}
		}
		ApplySimple(r.values, a_simple, a_regionAliases, a_base, a_baseParams);
		return r;
	}

	float CollisionRadiusFactor(const EntryMap& a_collision, const std::string& a_node)
	{
		int best = -1;
		float factor = 1.0f;
		for (auto& [key, params] : a_collision) {
			bool match = Util::IEquals(key, a_node) || (IsSelector(key) && MatchSelector(key, a_node));
			if (!match) {
				continue;
			}
			auto it = params.find("radius");
			if (it == params.end()) {
				continue;
			}
			int spec = Specificity(key);
			if (spec >= best) {
				best = spec;
				// radius only supports scaling; a plain number is treated as a factor too
				factor = it->second.w100.mode == Mode::Relative ? 1.0f + it->second.w100.v : it->second.w100.v;
			}
		}
		return std::clamp(factor, 0.0f, 10.0f);
	}

	std::string OtherSideName(const std::string& a_name)
	{
		auto swap = [](char c) { return c == 'L' ? 'R' : 'L'; };
		std::string n = a_name;
		if (n.empty()) {
			return {};
		}
		if (n.size() >= 2) {
			char last = n.back();
			char prev = n[n.size() - 2];
			if (IsSide(last) && (std::isdigit(static_cast<unsigned char>(prev)) || prev == '*')) {
				n.back() = swap(last);
				return n;
			}
			if (IsSide(n[0]) && std::isupper(static_cast<unsigned char>(n[1]))) {
				n[0] = swap(n[0]);
				return n;
			}
			if (IsSide(n[0]) && n[1] == ' ') {
				n[0] = swap(n[0]);
				return n;
			}
		}
		for (const char* pat : { " L ", " R " }) {
			auto pos = n.find(pat);
			if (pos != std::string::npos) {
				n[pos + 1] = swap(n[pos + 1]);
				return n;
			}
		}
		return {};
	}

	namespace
	{
		std::string MirrorParam(const std::string& p)
		{
			std::string out = p;
			auto a = out.find("Xmax");
			auto b = out.find("Xmin");
			if (a != std::string::npos) {
				out.replace(a, 4, "Xmin");
			} else if (b != std::string::npos) {
				out.replace(b, 4, "Xmax");
			}
			return out;
		}

		bool NegateOnMirror(const std::string& p)
		{
			return p.find("Xmax") != std::string::npos || p.find("Xmin") != std::string::npos ||
			       p == "rotationalZ" || p == "linearZspreadforceX";
		}

		Num MirrorNum(Num n, bool negate)
		{
			if (negate && n.mode != Mode::Factor) {
				n.v = -n.v;
			}
			return n;
		}
	}

	int Mirror(EntryMap& a_entries, char a_fromSide)
	{
		int written = 0;
		std::vector<std::pair<std::string, EntryParams>> adds;
		for (auto& [key, params] : a_entries) {
			char side = SideOf(key);
			if (side != a_fromSide) {
				continue;
			}
			auto target = OtherSideName(key);
			if (target.empty()) {
				continue;
			}
			EntryParams out;
			for (auto& [p, e] : params) {
				const bool neg = NegateOnMirror(p);
				out[MirrorParam(p)] = { MirrorNum(e.w100, neg), MirrorNum(e.w0, neg) };
				++written;
			}
			adds.emplace_back(target, std::move(out));
		}
		for (auto& [target, params] : adds) {
			auto& dst = a_entries[target];
			dst.clear();
			for (auto& [p, e] : params) {
				dst[p] = e;
			}
		}
		return written;
	}
}
