#include "SmpXml.h"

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

		float ElementValue(const std::vector<Element>& elems, const std::string& tag, float def)
		{
			for (auto& e : elems) {
				if (e.tag == tag) {
					auto copy = e.text;
					float v = def;
					auto gt = copy.find('>');
					auto lt = copy.find('<', gt == std::string::npos ? 0 : gt);
					if (gt != std::string::npos && lt != std::string::npos && ParseNum(copy.substr(gt + 1, lt - gt - 1), v)) {
						return v;
					}
				}
			}
			return def;
		}

		// Builds a full bone body: default elements overridden by the bone's own elements, then scaled.
		std::string BuildBone(const std::vector<Element>& defaults, const std::vector<Element>& own, const SmpParams& p)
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

		std::string BuildConstraint(const std::vector<Element>& defaults, const std::vector<Element>& own, const SmpParams& p)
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
			for (auto& e : merged) {
				if (e.tag == "linearLowerLimit" || e.tag == "linearUpperLimit" || e.tag == "angularLowerLimit" || e.tag == "angularUpperLimit") {
					ScaleXYZ(e.text, p.range);
				} else if (e.tag == "linearStiffness" || e.tag == "angularStiffness") {
					ScaleXYZ(e.text, p.stiffness);
				} else if (e.tag == "linearDamping" || e.tag == "angularDamping") {
					ScaleXYZ(e.text, p.damping);
				}
			}
			std::string out;
			for (auto& e : merged) {
				out += "\n            " + e.text;
			}
			return out + "\n        ";
		}
	}

	Result Adjust(const std::string& a_xml, const ParamsForBone& a_paramsFor)
	{
		Result r;
		std::string& out = r.text;
		out.reserve(a_xml.size() + 4096);

		std::vector<Element> boneDefault;        // current <bone-default>
		std::vector<Element> constraintDefault;  // current <generic-constraint-default>

		auto fail = [&](const std::string& why, std::size_t at) {
			r.error = std::format("{} (at byte {})", why, at);
			r.text.clear();
			return r;
		};

		std::size_t pos = 0;
		const auto& s = a_xml;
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

			// elements with a body we care about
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

				if (tag == "bone-default") {
					if (splitOk) {
						boneDefault = elems;
					}
					out += whole;
				} else if (tag == "generic-constraint-default") {
					if (splitOk) {
						constraintDefault = elems;
					}
					out += whole;
				} else if (tag == "bone") {
					const auto name = Attr(tagText, "name");
					const SmpParams* p = name.empty() ? nullptr : a_paramsFor(name);
					if (p && !p->IsNeutral() && splitOk) {
						out += tagText + BuildBone(boneDefault, elems, *p) + "</bone>";
						++r.bones;
					} else {
						out += whole;
					}
				} else if (tag == "generic-constraint") {
					auto a = Attr(tagText, "bodyA");
					auto b = Attr(tagText, "bodyB");
					const SmpParams* p = a.empty() ? nullptr : a_paramsFor(a);
					if (!p && !b.empty()) {
						p = a_paramsFor(b);
					}
					if (p && !p->IsNeutral() && splitOk) {
						out += tagText + BuildConstraint(constraintDefault, elems, *p) + "</generic-constraint>";
						++r.constraints;
					} else {
						out += whole;
					}
				} else {
					// stiffspring / conetwist: unchanged (different parameters)
					auto a = Attr(tagText, "bodyA");
					if (!a.empty() && a_paramsFor(a)) {
						++r.skippedOther;
					}
					out += whole;
				}
				pos = endPos;
				continue;
			}

			// self closing elements that inherit defaults
			if (selfClosing && tag == "bone") {
				const auto name = Attr(tagText, "name");
				const SmpParams* p = name.empty() ? nullptr : a_paramsFor(name);
				const float defMass = ElementValue(boneDefault, "mass", 0.0f);
				if (p && !p->IsNeutral() && defMass > 0.0f) {
					auto open = tagText.substr(0, tagText.size() - 2);
					while (!open.empty() && std::isspace(static_cast<unsigned char>(open.back()))) {
						open.pop_back();
					}
					out += open + ">" + BuildBone(boneDefault, {}, *p) + "</bone>";
					++r.bones;
				} else {
					out += tagText;
				}
				pos = gt + 1;
				continue;
			}
			if (selfClosing && tag == "generic-constraint") {
				auto a = Attr(tagText, "bodyA");
				auto b = Attr(tagText, "bodyB");
				const SmpParams* p = a.empty() ? nullptr : a_paramsFor(a);
				if (!p && !b.empty()) {
					p = a_paramsFor(b);
				}
				if (p && !p->IsNeutral()) {
					auto open = tagText.substr(0, tagText.size() - 2);
					while (!open.empty() && std::isspace(static_cast<unsigned char>(open.back()))) {
						open.pop_back();
					}
					out += open + ">" + BuildConstraint(constraintDefault, {}, *p) + "</generic-constraint>";
					++r.constraints;
				} else {
					out += tagText;
				}
				pos = gt + 1;
				continue;
			}

			out += tagText;
			pos = gt + 1;
		}

		// sanity: same number of bone / constraint openings as before
		auto count = [](const std::string& t, const char* what) {
			std::size_t n = 0, p = 0;
			while ((p = t.find(what, p)) != std::string::npos) {
				++n;
				++p;
			}
			return n;
		};
		if (count(a_xml, "<bone ") != count(out, "<bone ") || count(a_xml, "<generic-constraint ") != count(out, "<generic-constraint ")) {
			return fail("sanity check failed (element count changed)", 0);
		}
		return r;
	}
}
