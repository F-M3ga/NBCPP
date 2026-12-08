#include "CbpcFiles.h"
#include "Log.h"
#include "Util.h"

namespace NBCPP::Cbpc
{
	namespace
	{
		std::vector<std::string> Lines(const std::string& text)
		{
			std::vector<std::string> out;
			std::string line;
			std::istringstream iss(text);
			bool first = true;
			while (std::getline(iss, line)) {
				if (!line.empty() && line.back() == '\r') {
					line.pop_back();
				}
				if (first && line.compare(0, 3, "\xEF\xBB\xBF") == 0) {
					line.erase(0, 3);
				}
				first = false;
				out.push_back(line);
			}
			return out;
		}

		std::string StripComment(std::string s)
		{
			if (auto h = s.find('#'); h != std::string::npos) {
				s.erase(h);
			}
			return Util::Trim(s);
		}

		bool IsSpecialSection(const std::string& name)
		{
			for (const char* s : { "Options", "ExtraOptions", "PlayerNodes", "AffectedNodes", "ColliderNodes" }) {
				if (Util::IEquals(name, s)) {
					return true;
				}
			}
			return false;
		}

		// Sane limits for a collision sphere (vanilla/3BA values: coords < 50, radius < 20)
		constexpr float kMaxCoord = 200.0f;
		constexpr float kMaxRadius = 60.0f;

		// A sphere line CBPC cannot read must never be copied into an NBCPP file (decimal commas -> wrong / huge values)
		void SkipMalformed(std::ostringstream& a_out, const std::string& a_raw, const std::string& a_section, CollisionResult& a_r)
		{
			if (a_r.malformed++ == 0) {
				a_r.firstMalformed = "[" + a_section + "] " + Util::Trim(a_raw);
			}
			a_out << "# NBCPP left out (not 4 numbers per sphere - decimal comma?): " << Util::Trim(a_raw) << "\n";
		}

		bool ClampSphere(float (&v)[4])
		{
			bool changed = false;
			for (int c = 0; c < 3; ++c) {
				const float n = std::clamp(v[c], -kMaxCoord, kMaxCoord);
				changed = changed || n != v[c];
				v[c] = n;
			}
			const float r = std::clamp(v[3], 0.0f, kMaxRadius);
			changed = changed || (r != v[3] && v[3] > 0.0f);
			v[3] = r;
			return changed;
		}

		std::string Fmt(float v)
		{
			return Util::FormatFloat(std::round(v * 10000.0f) / 10000.0f);
		}

		// "x,y,z,r" -> scaled radius
		std::string ScalePoint(const std::string& p, float f, bool& ok)
		{
			auto parts = Util::SplitList(p, ',');
			if (parts.size() != 4) {
				ok = false;
				return Util::Trim(p);
			}
			float v[4]{};
			for (int c = 0; c < 4; ++c) {
				if (!Util::ParseFloat(Util::Trim(parts[static_cast<std::size_t>(c)]), v[c]) || !std::isfinite(v[c])) {
					ok = false;  // e.g. "1,25" written with a decimal comma
					return Util::Trim(p);
				}
			}
			const float r = v[3];
			return parts[0] + "," + parts[1] + "," + parts[2] + "," + Fmt(std::clamp(r * f, 0.0f, kMaxRadius));
		}

		std::string ScaleLine(const std::string& line, float f, bool& ok)
		{
			// weight groups separated by '|', capsule points separated by '&'
			std::string out;
			auto groups = Util::SplitList(line, '|');
			for (std::size_t g = 0; g < groups.size(); ++g) {
				auto points = Util::SplitList(groups[g], '&');
				std::string gs;
				for (std::size_t i = 0; i < points.size(); ++i) {
					gs += (i ? " & " : "") + ScalePoint(points[i], f, ok);
				}
				out += (g ? " | " : "") + gs;
			}
			return out;
		}
	}

	std::string HeaderNodeName(const std::string& a_line)
	{
		auto s = StripComment(a_line);
		if (s.empty() || s.front() != '[') {
			return {};
		}
		// CBPC splits the header on ':' (scale weight after it)
		auto colon = s.find(':');
		auto head = Util::Trim(colon == std::string::npos ? s : s.substr(0, colon));
		if (head.size() < 2 || head.back() != ']') {
			return {};
		}
		return Util::Trim(head.substr(1, head.size() - 2));
	}

	std::vector<MapLine> ParseMasterConfig(const std::string& a_text, const std::string& a_file)
	{
		std::vector<MapLine> out;
		bool inMap = false;
		for (auto line : Lines(a_text)) {
			line = StripComment(line);
			if (line.empty() || line == "<" || line == ">") {
				continue;
			}
			if (line.front() == '[' && line.find('=') == std::string::npos) {
				inMap = Util::IStartsWith(line, "[ConfigMap]");
				continue;
			}
			if (!inMap) {
				continue;
			}
			auto eq = line.find('=');
			if (eq == std::string::npos) {
				continue;
			}
			MapLine m;
			m.file = a_file;
			m.node = Util::Trim(line.substr(0, eq));
			auto rest = line.substr(eq + 1);
			auto eq2 = rest.find('=');
			m.alias = Util::Trim(eq2 == std::string::npos ? rest : rest.substr(0, eq2));
			if (eq2 != std::string::npos) {
				m.cond = ParseConditions(rest.substr(eq2 + 1));
			}
			if (!m.node.empty() && !m.alias.empty()) {
				out.push_back(std::move(m));
			}
		}
		return out;
	}

	BounceFile ParseBounceConfig(const std::string& a_text, const std::string& a_file)
	{
		BounceFile bf;
		bf.file = a_file;
		auto lines = Lines(a_text);
		if (!lines.empty() && lines.front().find("NBCPP generated") != std::string::npos) {
			bf.ours = true;
		}
		for (auto line : lines) {
			line = StripComment(line);
			if (line.empty()) {
				continue;
			}
			if (auto eq = line.find('='); eq != std::string::npos) {
				auto key = Util::Trim(line.substr(0, eq));
				auto val = Util::Trim(line.substr(eq + 1));
				if (key == "Conditions") {
					bf.conditional = true;
					bf.cond = ParseConditions(val);
				} else if (key == "Priority") {
					float p{};
					if (Util::ParseFloat(val, p)) {
						bf.priority = static_cast<int>(p);
					}
				}
				continue;
			}
			auto dot = line.find('.');
			if (dot == std::string::npos || dot == 0) {
				continue;
			}
			auto alias = line.substr(0, dot);
			auto toks = Util::SplitWs(line.substr(dot + 1));
			Value v;
			if (toks.size() >= 2 && Util::ParseFloat(toks[1], v.w100)) {
				v.w0 = v.w100;
				if (toks.size() >= 3) {
					Util::ParseFloat(toks[2], v.w0);
				}
				bf.values[alias][toks[0]] = v;
			}
		}
		return bf;
	}

	CollisionFile ParseCollisionConfig(const std::string& a_text, const std::string& a_file)
	{
		CollisionFile cf;
		cf.file = a_file;
		cf.isBase = Util::IEquals(a_file, "CBPCollisionConfig.txt");
		auto lines = Lines(a_text);
		if (!lines.empty() && lines.front().find("NBCPP generated") != std::string::npos) {
			cf.ours = true;
		}
		std::string section;
		for (auto& raw : lines) {
			auto line = StripComment(raw);
			if (line.empty()) {
				continue;
			}
			if (line.front() == '[') {
				section = HeaderNodeName(line);
				if (!section.empty() && !IsSpecialSection(section)) {
					cf.nodes.push_back(section);
				}
				continue;
			}
			if (Util::IEquals(section, "Options")) {
				auto eq = line.find('=');
				if (eq == std::string::npos) {
					continue;
				}
				auto key = Util::Trim(line.substr(0, eq));
				auto val = Util::Trim(line.substr(eq + 1));
				if (key == "Conditions") {
					cf.cond = ParseConditions(val);
				} else if (key == "Priority") {
					float p{};
					if (Util::ParseFloat(val, p)) {
						cf.priority = static_cast<int>(p);
					}
				}
			}
		}
		return cf;
	}

	CollisionResult BuildCollisionCopyEx(const std::string& a_source, const std::string& a_header,
		const std::string& a_conditions, int a_priority, const SphereFn& a_fn)
	{
		CollisionResult r;
		std::ostringstream out;
		out << a_header << "\n";
		out << "[Options]\n";
		out << "Conditions = " << a_conditions << "\n";
		out << "Priority = " << std::to_string(a_priority) << "\n\n";

		std::string section;
		bool special = true;
		std::set<std::string> changed;
		for (auto& raw : Lines(a_source)) {
			auto line = StripComment(raw);
			if (!line.empty() && line.front() == '[') {
				section = HeaderNodeName(line);
				special = section.empty() || IsSpecialSection(section);
				out << raw << "\n";
				continue;
			}
			if (Util::IEquals(section, "Options")) {
				auto eq = line.find('=');
				auto key = eq == std::string::npos ? std::string{} : Util::Trim(line.substr(0, eq));
				if (key == "Conditions" || key == "Priority") {
					out << "# (original) " << raw << "\n";
					continue;
				}
			}
			if (!special && !line.empty() && line.find(',') != std::string::npos && line.find('=') == std::string::npos) {
				bool ok = true;
				std::string res;
				auto groups = Util::SplitList(line, '|');
				const int ng = static_cast<int>(groups.size());
				for (int g = 0; g < ng && ok; ++g) {
					auto points = Util::SplitList(groups[static_cast<std::size_t>(g)], '&');
					std::string gs;
					for (std::size_t i = 0; i < points.size() && ok; ++i) {
						auto parts = Util::SplitList(points[i], ',');
						float v[4]{};
						if (parts.size() != 4) {
							ok = false;
							break;
						}
						for (int c = 0; c < 4; ++c) {
							ok = ok && Util::ParseFloat(Util::Trim(parts[static_cast<std::size_t>(c)]), v[c]) && std::isfinite(v[c]);
						}
						if (!ok) {
							break;
						}
						const float orig[4]{ v[0], v[1], v[2], v[3] };
						a_fn(section, g, ng, v[0], v[1], v[2], v[3]);
						if (!std::isfinite(v[0]) || !std::isfinite(v[1]) || !std::isfinite(v[2]) || !std::isfinite(v[3])) {
							ok = false;
							break;
						}
						if (ClampSphere(v)) {
							++r.clamped;
							Log::Info(std::format("Collision {}: sphere {},{},{},{} became {},{},{},{} - out of range, limited",
								section, Fmt(orig[0]), Fmt(orig[1]), Fmt(orig[2]), Fmt(orig[3]), Fmt(v[0]), Fmt(v[1]), Fmt(v[2]), Fmt(v[3])));
						}
						gs += (i ? " & " : "") + Fmt(v[0]) + "," + Fmt(v[1]) + "," + Fmt(v[2]) + "," + Fmt(std::max(v[3], 0.0f));
					}
					res += (g ? " | " : "") + gs;
				}
				if (ok) {
					auto hash = raw.find('#');
					out << res << (hash != std::string::npos ? " " + raw.substr(hash) : "") << "\n";
					changed.insert(section);
					continue;
				}
				SkipMalformed(out, raw, section, r);
				continue;
			}
			out << raw << "\n";
		}
		r.text = out.str();
		r.changedNodes = static_cast<int>(changed.size());
		return r;
	}

	CollisionResult BuildCollisionCopy(const std::string& a_source, const std::string& a_header,
		const std::string& a_conditions, int a_priority, const std::function<float(const std::string&)>& a_radiusFactor)
	{
		CollisionResult r;
		std::ostringstream out;
		out << a_header << "\n";
		out << "[Options]\n";
		out << "Conditions = " << a_conditions << "\n";
		out << "Priority = " << std::to_string(a_priority) << "\n\n";

		std::string section;
		float factor = 1.0f;
		std::set<std::string> changed;
		for (auto& raw : Lines(a_source)) {
			auto line = StripComment(raw);
			if (!line.empty() && line.front() == '[') {
				section = HeaderNodeName(line);
				factor = (section.empty() || IsSpecialSection(section)) ? 1.0f : a_radiusFactor(section);
				out << raw << "\n";
				continue;
			}
			if (Util::IEquals(section, "Options")) {
				auto eq = line.find('=');
				auto key = eq == std::string::npos ? std::string{} : Util::Trim(line.substr(0, eq));
				if (key == "Conditions" || key == "Priority") {
					out << "# (original) " << raw << "\n";  // replaced by the [Options] block at the top
					continue;
				}
			}
			if (!line.empty() && !section.empty() && !IsSpecialSection(section) && line.find(',') != std::string::npos && line.find('=') == std::string::npos) {
				bool ok = true;
				auto scaled = ScaleLine(line, std::fabs(factor - 1.0f) > 1e-4f ? factor : 1.0f, ok);
				if (!ok) {
					SkipMalformed(out, raw, section, r);
					continue;
				}
				if (std::fabs(factor - 1.0f) > 1e-4f) {
					auto hash = raw.find('#');
					out << scaled << (hash != std::string::npos ? " " + raw.substr(hash) : "") << "\n";
					changed.insert(section);
					continue;
				}
			}
			out << raw << "\n";
		}
		r.text = out.str();
		r.changedNodes = static_cast<int>(changed.size());
		return r;
	}
}
