#pragma once

// Small helpers without any game dependency (so they can be unit tested).

namespace NBCPP::Util
{
	std::string Trim(std::string s);
	std::string Lower(std::string s);
	bool IEquals(std::string_view a, std::string_view b);
	bool IContains(std::string_view haystack, std::string_view needle);
	bool IStartsWith(std::string_view s, std::string_view prefix);
	std::vector<std::string> SplitWs(const std::string& s);
	std::vector<std::string> SplitList(const std::string& s, char sep = ',');
	bool ParseFloat(std::string_view s, float& out);
	bool ParseBool(std::string_view s, bool def);
	std::string FormatFloat(float v);

	// Name usable as a file name: letters, digits, '_' and '-' (spaces become '_'), max 48 chars.
	std::string SafeName(const std::string& a_name);

	struct IniEntry
	{
		std::string section;
		std::string key;
		std::string value;
		int line{ 0 };
	};
	// Simple INI reader. Comments start with ';' or '#' at the start of a line.
	std::vector<IniEntry> ParseIni(const std::filesystem::path& a_path, bool* a_opened = nullptr);

	bool ReadText(const std::filesystem::path& a_path, std::string& a_out);
	std::string ReadFirstLine(const std::filesystem::path& a_path);

	// Writes via a temp file + rename so a crash never leaves a half written file.
	bool WriteTextAtomic(const std::filesystem::path& a_path, const std::string& a_text, std::string& a_err);

	// True if the file does not exist, or its first line contains a_marker.
	bool IsOursOrMissing(const std::filesystem::path& a_path, std::string_view a_marker);

	std::uint64_t Fnv1a(std::string_view s);
}
