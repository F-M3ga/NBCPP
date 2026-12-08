#include "Util.h"

namespace NBCPP::Util
{
	std::string Trim(std::string s)
	{
		auto notSpace = [](unsigned char c) { return !std::isspace(c); };
		s.erase(s.begin(), std::find_if(s.begin(), s.end(), notSpace));
		s.erase(std::find_if(s.rbegin(), s.rend(), notSpace).base(), s.end());
		return s;
	}

	std::string Lower(std::string s)
	{
		std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		return s;
	}

	bool IEquals(std::string_view a, std::string_view b)
	{
		if (a.size() != b.size()) {
			return false;
		}
		for (std::size_t i = 0; i < a.size(); ++i) {
			if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i]))) {
				return false;
			}
		}
		return true;
	}

	bool IContains(std::string_view haystack, std::string_view needle)
	{
		if (needle.empty()) {
			return true;
		}
		if (needle.size() > haystack.size()) {
			return false;
		}
		for (std::size_t i = 0; i + needle.size() <= haystack.size(); ++i) {
			if (IEquals(haystack.substr(i, needle.size()), needle)) {
				return true;
			}
		}
		return false;
	}

	bool IStartsWith(std::string_view s, std::string_view prefix)
	{
		return s.size() >= prefix.size() && IEquals(s.substr(0, prefix.size()), prefix);
	}

	std::vector<std::string> SplitWs(const std::string& s)
	{
		std::vector<std::string> out;
		std::istringstream iss(s);
		std::string tok;
		while (iss >> tok) {
			out.push_back(tok);
		}
		return out;
	}

	std::vector<std::string> SplitList(const std::string& s, char sep)
	{
		std::vector<std::string> out;
		std::string cur;
		std::istringstream iss(s);
		while (std::getline(iss, cur, sep)) {
			cur = Trim(cur);
			if (!cur.empty()) {
				out.push_back(cur);
			}
		}
		return out;
	}

	bool ParseFloat(std::string_view s, float& out)
	{
		const char* first = s.data();
		const char* last = s.data() + s.size();
		while (first != last && std::isspace(static_cast<unsigned char>(*first))) {
			++first;
		}
		if (first != last && *first == '+') {
			++first;
		}
		float v{};
		auto [ptr, ec] = std::from_chars(first, last, v);
		if (ec != std::errc{} || ptr == first || !std::isfinite(v)) {
			return false;
		}
		out = v;
		return true;
	}

	bool ParseBool(std::string_view s, bool def)
	{
		auto v = Lower(Trim(std::string(s)));
		if (v == "1" || v == "true" || v == "yes" || v == "on") {
			return true;
		}
		if (v == "0" || v == "false" || v == "no" || v == "off") {
			return false;
		}
		return def;
	}

	std::string FormatFloat(float v)
	{
		// Always plain decimals with a '.', never "1e-04" / "1e+05": CBPC does not read exponents
		if (!std::isfinite(v)) {
			return "0";
		}
		auto s = std::format("{:.6f}", v);
		while (!s.empty() && s.back() == '0') {
			s.pop_back();
		}
		if (!s.empty() && s.back() == '.') {
			s.pop_back();
		}
		if (s.empty() || s == "-0") {
			return "0";  // avoids "-0"
		}
		return s;
	}

	std::string SafeName(const std::string& a_name)
	{
		std::string out;
		for (unsigned char c : a_name) {
			if (std::isalnum(c) || c == '_' || c == '-') {
				out.push_back(static_cast<char>(c));
			} else if (c == ' ') {
				out.push_back('_');
			}
			if (out.size() >= 48) {
				break;
			}
		}
		return out;
	}

	std::vector<IniEntry> ParseIni(const std::filesystem::path& a_path, bool* a_opened)
	{
		std::vector<IniEntry> out;
		std::ifstream f(a_path);
		if (a_opened) {
			*a_opened = f.is_open();
		}
		if (!f.is_open()) {
			return out;
		}
		std::string section;
		std::string line;
		int lineNo = 0;
		while (std::getline(f, line)) {
			++lineNo;
			if (lineNo == 1 && line.compare(0, 3, "\xEF\xBB\xBF") == 0) {
				line.erase(0, 3);
			}
			line = Trim(line);
			if (line.empty() || line[0] == ';' || line[0] == '#') {
				continue;
			}
			if (line.front() == '[' && line.back() == ']') {
				section = Trim(line.substr(1, line.size() - 2));
				continue;
			}
			auto eq = line.find('=');
			if (eq == std::string::npos) {
				continue;
			}
			auto value = line.substr(eq + 1);
			// strip inline comments " ;" or " #"
			for (const char* c : { " ;", "\t;", " #", "\t#" }) {
				auto pos = value.find(c);
				if (pos != std::string::npos) {
					value.erase(pos);
				}
			}
			out.push_back({ section, Trim(line.substr(0, eq)), Trim(value), lineNo });
		}
		return out;
	}

	bool ReadText(const std::filesystem::path& a_path, std::string& a_out)
	{
		std::ifstream f(a_path, std::ios::binary);
		if (!f.is_open()) {
			return false;
		}
		std::ostringstream ss;
		ss << f.rdbuf();
		a_out = ss.str();
		return true;
	}

	std::string ReadFirstLine(const std::filesystem::path& a_path)
	{
		std::ifstream f(a_path);
		std::string line;
		if (f.is_open()) {
			std::getline(f, line);
		}
		return line;
	}

	bool WriteTextAtomic(const std::filesystem::path& a_path, const std::string& a_text, std::string& a_err)
	{
		std::error_code ec;
		if (a_path.has_parent_path()) {
			std::filesystem::create_directories(a_path.parent_path(), ec);
		}
		auto tmp = a_path;
		tmp += ".nbpptmp";
		{
			std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
			if (!f.is_open()) {
				a_err = "cannot open for writing: " + tmp.string();
				return false;
			}
			f << a_text;
			f.flush();
			if (!f.good()) {
				a_err = "write failed: " + tmp.string();
				return false;
			}
		}
		std::filesystem::rename(tmp, a_path, ec);
		if (ec) {
			// rename over an existing file can fail on some setups: fall back to direct write
			std::filesystem::remove(tmp, ec);
			std::ofstream f(a_path, std::ios::binary | std::ios::trunc);
			if (!f.is_open()) {
				a_err = "cannot open for writing: " + a_path.string();
				return false;
			}
			f << a_text;
			if (!f.good()) {
				a_err = "write failed: " + a_path.string();
				return false;
			}
		}
		return true;
	}

	bool IsOursOrMissing(const std::filesystem::path& a_path, std::string_view a_marker)
	{
		std::error_code ec;
		if (!std::filesystem::exists(a_path, ec)) {
			return true;
		}
		return ReadFirstLine(a_path).find(a_marker) != std::string::npos;
	}

	std::uint64_t Fnv1a(std::string_view s)
	{
		std::uint64_t h = 1469598103934665603ull;
		for (unsigned char c : s) {
			h ^= c;
			h *= 1099511628211ull;
		}
		return h;
	}
}
