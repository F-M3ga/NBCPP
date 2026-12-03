#include "SmpXml.h"
#include "Resolve.h"
#include "Util.h"

namespace NBCPP::SmpXml
{
	namespace
	{
		struct Element
		{
			std::string tag;
			std::string text;  // full element text
		};

		bool IsNameChar(char c)
		{
			return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_' || c == ':' || c == '.';
		}

		// Finds the '>' ending the tag that starts at a_lt, honouring quotes.
		std::size_t FindTagEnd(const std::string& s, std::size_t a_lt)
		{
			char quote = 0;
			for (std::size_t i = a_lt + 1; i < s.size(); ++i) {
				char c = s[i];
				if (quote) {
					if (c == quote) {
						quote = 0;
					}
				} else if (c == '"' || c == '\'') {
					quote = c;
				} else if (c == '>') {
					return i;
				}
			}
			return std::string::npos;
		}

		std::string TagName(const std::string& s, std::size_t a_lt)
		{
			std::size_t i = a_lt + 1;
			if (i < s.size() && s[i] == '/') {
				++i;
			}
			std::size_t start = i;
			while (i < s.size() && IsNameChar(s[i])) {
				++i;
			}
			return s.substr(start, i - start);
		}

		std::string Attr(const std::string& a_tagText, const std::string& a_name)
		{
			std::size_t pos = 0;
			while ((pos = a_tagText.find(a_name, pos)) != std::string::npos) {
				// must be a whole attribute name
				bool startOk = pos > 0 && (std::isspace(static_cast<unsigned char>(a_tagText[pos - 1])));
				std::size_t i = pos + a_name.size();
				while (i < a_tagText.size() && std::isspace(static_cast<unsigned char>(a_tagText[i]))) {
					++i;
				}
				if (startOk && i < a_tagText.size() && a_tagText[i] == '=') {
					++i;
					while (i < a_tagText.size() && std::isspace(static_cast<unsigned char>(a_tagText[i]))) {
						++i;
					}
					if (i < a_tagText.size() && (a_tagText[i] == '"' || a_tagText[i] == '\'')) {
						char q = a_tagText[i];
						auto end = a_tagText.find(q, i + 1);
						if (end != std::string::npos) {
							return a_tagText.substr(i + 1, end - i - 1);
						}
					}
				}
				pos += a_name.size();
			}
			return {};
		}

		bool ParseNum(const std::string& s, float& out)
		{
			std::string t;
			for (char c : s) {
				if (!std::isspace(static_cast<unsigned char>(c))) {
					t.push_back(c);
				}
			}
			if (t.empty()) {
				return false;
			}
			const char* first = t.data();
			const char* last = t.data() + t.size();
			if (*first == '+') {
				++first;
			}
			auto [ptr, ec] = std::from_chars(first, last, out);
			return ec == std::errc{} && ptr == last && std::isfinite(out);
		}

		std::string Num(float v)
		{
			if (std::fabs(v) < 1e-9f) {
				return "0";
			}
			return std::format("{}", v);
		}

		// Finds "</tag>" after a_from. Returns npos when missing.
		std::size_t FindClose(const std::string& s, const std::string& tag, std::size_t a_from)
		{
			return s.find("</" + tag + ">", a_from);
		}

		// Splits an inner fragment into its top-level elements (text and comments are dropped).
		bool SplitElements(const std::string& inner, std::vector<Element>& out)
		{
			std::size_t pos = 0;
			while (true) {
				auto lt = inner.find('<', pos);
				if (lt == std::string::npos) {
					return true;
				}
				if (inner.compare(lt, 4, "<!--") == 0) {
					auto end = inner.find("-->", lt + 4);
					if (end == std::string::npos) {
						return false;
					}
					pos = end + 3;
					continue;
				}
				auto gt = FindTagEnd(inner, lt);
				if (gt == std::string::npos) {
					return false;
				}
				auto tag = TagName(inner, lt);
				if (tag.empty() || inner[lt + 1] == '/') {
					return false;
				}
				if (inner[gt - 1] == '/') {
					out.push_back({ tag, inner.substr(lt, gt - lt + 1) });
					pos = gt + 1;
					continue;
				}
				auto close = FindClose(inner, tag, gt + 1);
				if (close == std::string::npos) {
					return false;
				}
				auto end = close + tag.size() + 3;
				out.push_back({ tag, inner.substr(lt, end - lt) });
				pos = end;
			}
		}

		// <tag>value</tag>
		bool ScaleText(std::string& elementText, const std::function<float(float)>& fn)
		{
			auto gt = elementText.find('>');
			auto lt = elementText.find('<', gt == std::string::npos ? 0 : gt);
			if (gt == std::string::npos || lt == std::string::npos) {
				return false;
			}
			float v{};
			if (!ParseNum(elementText.substr(gt + 1, lt - gt - 1), v)) {
				return false;
			}
			elementText = elementText.substr(0, gt + 1) + Num(fn(v)) + elementText.substr(lt);
			return true;
		}

		// <tag x="1" y="2" z="3"/>
		bool ScaleXYZ(std::string& elementText, float mul)
		{
			bool any = false;
			for (const char* axis : { "x", "y", "z" }) {
				std::string key = std::string(" ") + axis + "=\"";
				auto pos = elementText.find(key);
				if (pos == std::string::npos) {
					continue;
				}
				auto start = pos + key.size();
				auto end = elementText.find('"', start);
				if (end == std::string::npos) {
					continue;
				}
				float v{};
				if (!ParseNum(elementText.substr(start, end - start), v)) {
					continue;
				}
				elementText = elementText.substr(0, start) + Num(v * mul) + elementText.substr(end);
				any = true;
			}
			return any;
		}

		float BoneDamping(float d, float mul)
		{
			// bullet damping is 0..1 (fraction of velocity removed per second); keep it in range
			d = std::clamp(d, 0.0f, 0.999f);
			float out = 1.0f - (1.0f - d) / std::max(mul, 0.05f);
			return std::clamp(out, 0.0f, 0.999f);
		}

		bool ReadText(const std::string& elementText, float& v)
		{
			auto gt = elementText.find('>');
			auto lt = elementText.find('<', gt == std::string::npos ? 0 : gt);
			return gt != std::string::npos && lt != std::string::npos && ParseNum(elementText.substr(gt + 1, lt - gt - 1), v);
		}

		bool ReadAxis(const std::string& elementText, char axis, float& v)
		{
			std::string key = std::string(" ") + axis + "=\"";
			auto pos = elementText.find(key);
			if (pos == std::string::npos) {
				return false;
			}
			auto start = pos + key.size();
			auto end = elementText.find('"', start);
			return end != std::string::npos && ParseNum(elementText.substr(start, end - start), v);
		}

		// <tag x="1" y="2" z="3"/>: fn(axisIndex, value) -> new value
		void EditXYZ(std::string& elementText, const std::function<float(int, float)>& fn)
		{
			int i = 0;
			for (const char* axis : { "x", "y", "z" }) {
				std::string key = std::string(" ") + axis + "=\"";
				auto pos = elementText.find(key);
				if (pos != std::string::npos) {
					auto start = pos + key.size();
					auto end = elementText.find('"', start);
					float v{};
					if (end != std::string::npos && ParseNum(elementText.substr(start, end - start), v)) {
						elementText = elementText.substr(0, start) + Num(fn(i, v)) + elementText.substr(end);
					}
				}
				++i;
			}
		}

		float ApplyNum(const NBCPP::Num& n, float base)
		{
			float out = base;
			Resolve::Apply(n, base, out);
			return std::isfinite(out) ? out : base;
		}

		// bone parameter name -> xml element
		struct BoneField
		{
			const char* param;
			const char* tag;
			bool xyz;
		};
		constexpr BoneField kBoneFields[] = {
			{ "mass", "mass", false },
			{ "gravity", "gravity-factor", false },
			{ "linearDamping", "linearDamping", false },
			{ "angularDamping", "angularDamping", false },
			{ "friction", "friction", false },
			{ "rollingFriction", "rollingFriction", false },
			{ "restitution", "restitution", false },
			{ "inertia", "inertia", true },
		};

		struct JointField
		{
			const char* param;
			const char* tag;
		};
		constexpr JointField kJointFields[] = {
			{ "jointLinearLower", "linearLowerLimit" },
			{ "jointLinearUpper", "linearUpperLimit" },
			{ "jointAngularLower", "angularLowerLimit" },
			{ "jointAngularUpper", "angularUpperLimit" },
			{ "jointLinearStiffness", "linearStiffness" },
			{ "jointAngularStiffness", "angularStiffness" },
			{ "jointLinearDamping", "linearDamping" },
			{ "jointAngularDamping", "angularDamping" },
			{ "jointLinearRest", "linearEquilibrium" },
			{ "jointAngularRest", "angularEquilibrium" },
			{ "jointLinearBounce", "linearBounce" },
			{ "jointAngularBounce", "angularBounce" },
		};

		// value for "param" or "paramX"/"paramY"/"paramZ" (axis wins)
		const NBCPP::Num* FindValue(const std::map<std::string, NBCPP::Num>& values, const std::string& param, int axis)
		{
			if (axis >= 0) {
				static const char* ax[] = { "X", "Y", "Z" };
				if (auto it = values.find(param + ax[axis]); it != values.end()) {
					return &it->second;
				}
			}
			if (auto it = values.find(param); it != values.end()) {
				return &it->second;
			}
			return nullptr;
		}

		std::vector<Element> Merge(const std::vector<Element>& defaults, const std::vector<Element>& own)
		{
			std::vector<Element> merged = defaults;
			for (auto& e : own) {
				auto it = std::find_if(merged.begin(), merged.end(), [&](const Element& m) { return m.tag == e.tag; });
				if (it != merged.end()) {
					it->text = e.text;
				} else {
					merged.push_back(e);
				}
			}
			return merged;
		}

		Element* FindElem(std::vector<Element>& elems, const std::string& tag)
		{
			auto it = std::find_if(elems.begin(), elems.end(), [&](const Element& e) { return e.tag == tag; });
			return it == elems.end() ? nullptr : &*it;
		}

		// Builds a full bone body: default elements overridden by the bone's own elements, then tuned.
		std::string BuildBone(const std::vector<Element>& defaults, const std::vector<Element>& own, const BoneTuning& t)
		{
			auto merged = Merge(defaults, own);
			// 1. per bone values (exact / +- / x of the file's value)
			for (auto& f : kBoneFields) {
				bool any = false;
				for (int a = -1; a < 3; ++a) {
					any = any || FindValue(t.values, f.param, a) != nullptr;
				}
				if (!any) {
					continue;
				}
				Element* e = FindElem(merged, f.tag);
				if (!e) {
					merged.push_back({ f.tag, f.xyz ? std::format("<{} x=\"0\" y=\"0\" z=\"0\"/>", f.tag) :
					                                   std::format("<{}>{}</{}>", f.tag, f.param == std::string("gravity") ? "1" : "0", f.tag) });
					e = &merged.back();
				}
				if (f.xyz) {
					EditXYZ(e->text, [&](int axis, float v) {
						const auto* n = FindValue(t.values, f.param, axis);
						return n ? ApplyNum(*n, v) : v;
					});
				} else {
					const auto* n = FindValue(t.values, f.param, -1);
					ScaleText(e->text, [&](float v) {
						float out = ApplyNum(*n, v);
						if (f.param == std::string("linearDamping") || f.param == std::string("angularDamping")) {
							out = std::clamp(out, 0.0f, 0.999f);
						}
						return std::max(out, f.param == std::string("gravity") ? -100.0f : 0.0f);
					});
				}
			}
			// 2. region multipliers (preset sliders) on top
			const auto& p = t.mult;
			bool hasGravity = false;
			for (auto& e : merged) {
				if (e.tag == "mass") {
					ScaleText(e.text, [&](float v) { return p.frozen ? 0.0f : v * p.weight; });
				} else if (e.tag == "gravity-factor") {
					hasGravity = true;
					ScaleText(e.text, [&](float v) { return v * p.gravity; });
				} else if (e.tag == "linearDamping" || e.tag == "angularDamping") {
					ScaleText(e.text, [&](float v) { return BoneDamping(v, p.damping); });
				}
			}
			if (!hasGravity && std::fabs(p.gravity - 1.0f) > 1e-4f) {
				merged.push_back({ "gravity-factor", "<gravity-factor>" + Num(p.gravity) + "</gravity-factor>" });
			}
			std::string out;
			for (auto& e : merged) {
				out += "\n        " + e.text;
			}
			return out + "\n    ";
		}

		// a_own: tuning of bodyA (per bone values used), a_mult: multipliers (from bodyA or bodyB)
		std::string BuildConstraint(const std::vector<Element>& defaults, const std::vector<Element>& own, const BoneTuning* a_own, const SmpParams& a_mult)
		{
			auto merged = Merge(defaults, own);
			if (a_own) {
				for (auto& f : kJointFields) {
					bool any = false;
					for (int a = -1; a < 3; ++a) {
						any = any || FindValue(a_own->values, f.param, a) != nullptr;
					}
					if (!any) {
						continue;
					}
					Element* e = FindElem(merged, f.tag);
					if (!e) {
						merged.push_back({ f.tag, std::format("<{} x=\"0\" y=\"0\" z=\"0\"/>", f.tag) });
						e = &merged.back();
					}
					EditXYZ(e->text, [&](int axis, float v) {
						const auto* n = FindValue(a_own->values, f.param, axis);
						return n ? ApplyNum(*n, v) : v;
					});
				}
			}
			for (auto& e : merged) {
				if (e.tag == "linearLowerLimit" || e.tag == "linearUpperLimit" || e.tag == "angularLowerLimit" || e.tag == "angularUpperLimit") {
					EditXYZ(e.text, [&](int, float v) { return v * a_mult.range; });
				} else if (e.tag == "linearStiffness" || e.tag == "angularStiffness") {
					EditXYZ(e.text, [&](int, float v) { return v * a_mult.stiffness; });
				} else if (e.tag == "linearDamping" || e.tag == "angularDamping") {
					EditXYZ(e.text, [&](int, float v) { return v * a_mult.damping; });
				}
			}
			std::string out;
			for (auto& e : merged) {
				out += "\n            " + e.text;
			}
			return out + "\n        ";
		}

		std::string OpenOf(const std::string& tagText)
		{
			auto open = tagText.substr(0, tagText.size() - 2);
			while (!open.empty() && std::isspace(static_cast<unsigned char>(open.back()))) {
				open.pop_back();
			}
			return open + ">";
		}

		// Walks the file. Callbacks get the merged elements; their return value replaces the element (empty = unchanged).
		struct Walker
		{
			std::function<std::string(const std::string& name, const std::string& open, const std::vector<Element>& own, const std::vector<Element>& defaults)> bone;
			std::function<std::string(const std::string& a, const std::string& b, const std::string& open, const std::vector<Element>& own, const std::vector<Element>& defaults)> constraint;
			std::function<void(const std::string& a)> otherConstraint;
			std::function<void(const std::string& name)> kinematic;  // self-closing bone under a mass 0 default
		};

		std::string Walk(const std::string& s, const Walker& w, std::string& error)
		{
			std::string out;
			out.reserve(s.size() + 4096);
			std::vector<Element> boneDefault;
			std::vector<Element> constraintDefault;
			auto fail = [&](const std::string& why, std::size_t at) {
				error = std::format("{} (at byte {})", why, at);
				return std::string{};
			};
			std::size_t pos = 0;
			while (pos < s.size()) {
				auto lt = s.find('<', pos);
				if (lt == std::string::npos) {
					out.append(s, pos, std::string::npos);
					break;
				}
				out.append(s, pos, lt - pos);
				if (s.compare(lt, 4, "<!--") == 0) {
					auto end = s.find("-->", lt + 4);
					if (end == std::string::npos) {
						return fail("unterminated comment", lt);
					}
					out.append(s, lt, end + 3 - lt);
					pos = end + 3;
					continue;
				}
				if (s.compare(lt, 2, "<?") == 0 || s.compare(lt, 2, "<!") == 0) {
					auto end = s.find('>', lt);
					if (end == std::string::npos) {
						return fail("unterminated declaration", lt);
					}
					out.append(s, lt, end + 1 - lt);
					pos = end + 1;
					continue;
				}
				auto gt = FindTagEnd(s, lt);
				if (gt == std::string::npos) {
					return fail("unterminated tag", lt);
				}
				const bool closing = s[lt + 1] == '/';
				const bool selfClosing = s[gt - 1] == '/';
				const auto tag = TagName(s, lt);
				const auto tagText = s.substr(lt, gt - lt + 1);
				if (closing || tag.empty()) {
					out += tagText;
					pos = gt + 1;
					continue;
				}
				if (!selfClosing && (tag == "bone-default" || tag == "generic-constraint-default" || tag == "bone" || tag == "generic-constraint" ||
										tag == "stiffspring-constraint" || tag == "conetwist-constraint")) {
					auto close = FindClose(s, tag, gt + 1);
					if (close == std::string::npos) {
						return fail("missing </" + tag + ">", lt);
					}
					const auto inner = s.substr(gt + 1, close - gt - 1);
					const auto endPos = close + tag.size() + 3;
					const auto whole = s.substr(lt, endPos - lt);
					std::vector<Element> elems;
					const bool splitOk = SplitElements(inner, elems);
					std::string replaced;
					if (tag == "bone-default") {
						if (splitOk) {
							boneDefault = elems;
						}
					} else if (tag == "generic-constraint-default") {
						if (splitOk) {
							constraintDefault = elems;
						}
					} else if (tag == "bone" && splitOk) {
						replaced = w.bone(Attr(tagText, "name"), tagText, elems, boneDefault);
					} else if (tag == "generic-constraint" && splitOk) {
						replaced = w.constraint(Attr(tagText, "bodyA"), Attr(tagText, "bodyB"), tagText, elems, constraintDefault);
					} else if (tag != "bone" && tag != "generic-constraint" && w.otherConstraint) {
						w.otherConstraint(Attr(tagText, "bodyA"));
					}
					out += replaced.empty() ? whole : replaced;
					pos = endPos;
					continue;
				}
				if (selfClosing && tag == "bone") {
					float defMass = 0.0f;
					for (auto& e : boneDefault) {
						if (e.tag == "mass") {
							ReadText(e.text, defMass);
						}
					}
					std::string replaced = defMass > 0.0f ? w.bone(Attr(tagText, "name"), OpenOf(tagText), {}, boneDefault) : std::string{};
					if (defMass <= 0.0f && w.kinematic) {
						w.kinematic(Attr(tagText, "name"));
					}
					out += replaced.empty() ? tagText : replaced;
					pos = gt + 1;
					continue;
				}
				if (selfClosing && tag == "generic-constraint") {
					std::string replaced = w.constraint(Attr(tagText, "bodyA"), Attr(tagText, "bodyB"), OpenOf(tagText), {}, constraintDefault);
					out += replaced.empty() ? tagText : replaced;
					pos = gt + 1;
					continue;
				}
				out += tagText;
				pos = gt + 1;
			}
			return out;
		}

		std::size_t Count(const std::string& t, const char* what)
		{
			std::size_t n = 0, p = 0;
			while ((p = t.find(what, p)) != std::string::npos) {
				++n;
				++p;
			}
			return n;
		}
	}

	Result Adjust(const std::string& a_xml, const TuningFor& a_tuningFor)
	{
		Result r;
		std::map<std::string, std::optional<BoneTuning>> cache;
		auto tuning = [&](const std::string& bone) -> const BoneTuning* {
			if (bone.empty()) {
				return nullptr;
			}
			auto it = cache.find(bone);
			if (it == cache.end()) {
				BoneTuning t;
				std::optional<BoneTuning> v;
				if (a_tuningFor(bone, t) && !t.Neutral()) {
					v = t;
				}
				it = cache.emplace(bone, v).first;
			}
			return it->second ? &*it->second : nullptr;
		};

		Walker w;
		w.bone = [&](const std::string& name, const std::string& open, const std::vector<Element>& own, const std::vector<Element>& defaults) -> std::string {
			const auto* t = tuning(name);
			if (!t) {
				return {};
			}
			++r.bones;
			return open + BuildBone(defaults, own, *t) + "</bone>";
		};
		w.constraint = [&](const std::string& a, const std::string& b, const std::string& open, const std::vector<Element>& own, const std::vector<Element>& defaults) -> std::string {
			const auto* ta = tuning(a);
			const auto* tb = ta ? nullptr : tuning(b);
			if (!ta && !tb) {
				return {};
			}
			const SmpParams& mult = ta ? ta->mult : tb->mult;
			BoneTuning joint;
			if (ta) {
				joint.values = JointValuesFor(ta->values, b);
			}
			const bool ownValues = !joint.values.empty();
			if (!ownValues && mult.IsNeutral()) {
				return {};
			}
			++r.constraints;
			return open + BuildConstraint(defaults, own, ownValues ? &joint : nullptr, mult) + "</generic-constraint>";
		};
		w.otherConstraint = [&](const std::string& a) {
			if (tuning(a)) {
				++r.skippedOther;
			}
		};
		std::string error;
		r.text = Walk(a_xml, w, error);
		if (!error.empty()) {
			r.error = error;
			r.text.clear();
			return r;
		}
		if (Count(a_xml, "<bone ") != Count(r.text, "<bone ") || Count(a_xml, "<generic-constraint ") != Count(r.text, "<generic-constraint ")) {
			r.error = "sanity check failed (element count changed)";
			r.text.clear();
		}
		return r;
	}

	std::vector<BoneInfo> Describe(const std::string& a_xml)
	{
		std::vector<BoneInfo> out;
		auto find = [&](const std::string& name) -> BoneInfo& {
			auto it = std::find_if(out.begin(), out.end(), [&](const BoneInfo& b) { return b.name == name; });
			if (it != out.end()) {
				return *it;
			}
			out.push_back({ name, {} });
			return out.back();
		};
		Walker w;
		w.bone = [&](const std::string& name, const std::string&, const std::vector<Element>& own, const std::vector<Element>& defaults) -> std::string {
			auto merged = Merge(defaults, own);
			float mass = 0.0f;
			if (auto* e = FindElem(merged, "mass")) {
				ReadText(e->text, mass);
			}
			if (name.empty() || mass <= 0.0f) {
				return {};
			}
			auto& info = find(name);
			for (auto& f : kBoneFields) {
				auto* e = FindElem(merged, f.tag);
				if (!e) {
					continue;
				}
				if (f.xyz) {
					for (int a = 0; a < 3; ++a) {
						float v{};
						if (ReadAxis(e->text, "xyz"[a], v)) {
							info.values[std::string(f.param) + "XYZ"[a]] = v;
						}
					}
				} else {
					float v{};
					if (ReadText(e->text, v)) {
						info.values[f.param] = v;
					}
				}
			}
			return {};
		};
		w.constraint = [&](const std::string& a, const std::string&, const std::string&, const std::vector<Element>& own, const std::vector<Element>& defaults) -> std::string {
			if (a.empty()) {
				return {};
			}
			auto merged = Merge(defaults, own);
			auto& info = find(a);
			for (auto& f : kJointFields) {
				auto* e = FindElem(merged, f.tag);
				if (!e) {
					continue;
				}
				for (int ax = 0; ax < 3; ++ax) {
					float v{};
					if (ReadAxis(e->text, "xyz"[ax], v)) {
						info.values[std::string(f.param) + "XYZ"[ax]] = v;
					}
				}
			}
			return {};
		};
		std::string error;
		Walk(a_xml, w, error);
		// only bones that move (mass > 0) - constraints of kinematic bones are dropped
		std::erase_if(out, [](const BoneInfo& b) { return !b.values.count("mass"); });
		return out;
	}

	std::vector<std::string> BoneParams()
	{
		std::vector<std::string> out;
		for (auto& f : kBoneFields) {
			out.push_back(f.param);
		}
		for (auto& f : kJointFields) {
			out.push_back(f.param);
		}
		return out;
	}

	std::string MarkCopy(const std::string& a_xml, const std::string& a_comment)
	{
		std::string text = a_comment;
		for (std::size_t p = 0; (p = text.find("--", p)) != std::string::npos;) {
			text.replace(p, 2, "-");  // "--" is not allowed inside xml comments
		}
		const std::string comment = "<!-- " + text + " -->";
		const bool bom = a_xml.size() >= 8 && a_xml.compare(0, 3, "\xEF\xBB\xBF") == 0;
		if (a_xml.rfind("<?xml", 0) == 0 || (bom && a_xml.compare(3, 5, "<?xml") == 0)) {
			auto end = a_xml.find("?>");
			if (end != std::string::npos) {
				return a_xml.substr(0, end + 2) + comment + a_xml.substr(end + 2);
			}
		}
		return comment + "\n" + a_xml;
	}

	std::map<std::string, NBCPP::Num> JointValuesFor(const std::map<std::string, NBCPP::Num>& a_values, const std::string& a_bodyB)
	{
		std::map<std::string, NBCPP::Num> out;
		std::map<std::string, std::size_t> specificity;
		for (auto& [k, v] : a_values) {
			auto at = k.find('@');
			if (at == std::string::npos) {
				if (!specificity.count(k)) {
					out[k] = v;
					specificity[k] = 0;
				}
				continue;
			}
			const auto param = k.substr(0, at);
			const auto target = k.substr(at + 1);
			if (target.empty() || !Util::IContains(a_bodyB, target)) {
				continue;
			}
			auto it = specificity.find(param);
			if (it == specificity.end() || target.size() >= it->second) {
				out[param] = v;
				specificity[param] = target.size();
			}
		}
		return out;
	}

	FileInfo Read(const std::string& a_xml)
	{
		FileInfo info;
		info.dynamic = Describe(a_xml);
		// bones that only follow the animation + constraints
		Walker w;
		w.bone = [&](const std::string& name, const std::string&, const std::vector<Element>& own, const std::vector<Element>& defaults) -> std::string {
			auto merged = Merge(defaults, own);
			float mass = 0.0f;
			if (auto* e = FindElem(merged, "mass")) {
				ReadText(e->text, mass);
			}
			if (!name.empty() && mass <= 0.0f) {
				info.kinematic.push_back(name);
			}
			return {};
		};
		w.kinematic = [&](const std::string& name) {
			if (!name.empty()) {
				info.kinematic.push_back(name);
			}
		};
		w.constraint = [&](const std::string& a, const std::string& b, const std::string&, const std::vector<Element>& own, const std::vector<Element>& defaults) -> std::string {
			ConstraintInfo ci{ a, b, {} };
			for (auto& e : Merge(defaults, own)) {
				for (auto& f : kJointFields) {
					if (e.tag != f.tag) {
						continue;
					}
					for (int ax = 0; ax < 3; ++ax) {
						float v{};
						if (ReadAxis(e.text, "xyz"[ax], v)) {
							ci.values[std::string(f.param) + "XYZ"[ax]] = v;
						}
					}
				}
			}
			info.constraints.push_back(std::move(ci));
			return {};
		};
		w.otherConstraint = [&](const std::string&) { ++info.otherConstraints; };
		std::string error;
		Walk(a_xml, w, error);
		info.error = error;
		// a bone listed again later with mass wins - keep "kinematic" only for bones that never move
		std::erase_if(info.kinematic, [&](const std::string& n) {
			return std::any_of(info.dynamic.begin(), info.dynamic.end(), [&](const BoneInfo& b) { return b.name == n; });
		});
		std::sort(info.kinematic.begin(), info.kinematic.end());
		info.kinematic.erase(std::unique(info.kinematic.begin(), info.kinematic.end()), info.kinematic.end());

		// collision shapes
		for (const char* kind : { "per-triangle-shape", "per-vertex-shape" }) {
			const std::string open = std::string("<") + kind;
			std::size_t pos = 0;
			while ((pos = a_xml.find(open, pos)) != std::string::npos) {
				auto gt = FindTagEnd(a_xml, pos);
				if (gt == std::string::npos) {
					break;
				}
				ShapeInfo s;
				s.kind = kind;
				s.name = Attr(a_xml.substr(pos, gt - pos + 1), "name");
				std::size_t end = gt + 1;
				if (a_xml[gt - 1] != '/') {
					auto close = FindClose(a_xml, kind, gt + 1);
					end = close == std::string::npos ? a_xml.size() : close;
					std::vector<Element> elems;
					SplitElements(a_xml.substr(gt + 1, end - gt - 1), elems);
					for (auto& e : elems) {
						auto t1 = e.text.find('>');
						auto t2 = e.text.rfind('<');
						if (t1 == std::string::npos || t2 == std::string::npos || t2 <= t1) {
							continue;
						}
						auto val = Util::Trim(e.text.substr(t1 + 1, t2 - t1 - 1));
						if (e.tag == "tag") {
							s.tags.push_back(val);
						} else if (e.tag == "no-collide-with-tag") {
							s.noCollide.push_back(val);
						} else if (e.tag == "can-collide-with-tag") {
							s.canCollide.push_back(val);
						}
					}
				}
				info.shapes.push_back(std::move(s));
				pos = end;
			}
		}
		return info;
	}

	std::string EditShapes(const std::string& a_xml, const std::string& a_shapeTag, const std::vector<std::string>& a_addNoCollide, bool a_disable, int& a_changed)
	{
		a_changed = 0;
		std::string s = a_xml;
		for (const char* kind : { "per-triangle-shape", "per-vertex-shape" }) {
			const std::string open = std::string("<") + kind;
			std::size_t pos = 0;
			while ((pos = s.find(open, pos)) != std::string::npos) {
				auto gt = FindTagEnd(s, pos);
				if (gt == std::string::npos || s[gt - 1] == '/') {
					pos = gt == std::string::npos ? s.size() : gt + 1;
					continue;
				}
				auto close = FindClose(s, kind, gt + 1);
				if (close == std::string::npos) {
					break;
				}
				std::string inner = s.substr(gt + 1, close - gt - 1);
				// does this shape carry the tag?
				std::size_t tagEnd = std::string::npos;
				for (std::size_t p = 0; (p = inner.find("<tag>", p)) != std::string::npos;) {
					auto e = inner.find("</tag>", p);
					if (e == std::string::npos) {
						break;
					}
					if (Util::IEquals(Util::Trim(inner.substr(p + 5, e - p - 5)), a_shapeTag)) {
						tagEnd = e + 6;
						break;
					}
					p = e;
				}
				if (tagEnd == std::string::npos) {
					pos = close + 1;
					continue;
				}
				std::string openTag = s.substr(pos, gt - pos + 1);
				if (a_disable) {
					auto name = Attr(openTag, "name");
					if (!name.empty() && !name.ends_with("_NBCPPOFF")) {
						auto np = openTag.find(name);
						openTag.replace(np, name.size(), name + "_NBCPPOFF");
						++a_changed;
					}
				} else {
					std::string add;
					for (auto& t : a_addNoCollide) {
						if (inner.find("<no-collide-with-tag>" + t + "</no-collide-with-tag>") == std::string::npos) {
							add += "\n\t\t<no-collide-with-tag>" + t + "</no-collide-with-tag>";
						}
					}
					if (!add.empty()) {
						inner.insert(tagEnd, add);
						++a_changed;
					}
				}
				const std::string rebuilt = openTag + inner;
				s.replace(pos, close - pos, rebuilt);
				pos = pos + rebuilt.size() + 1;
			}
		}
		return s;
	}
}
