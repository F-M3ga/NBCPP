#include "Presets.h"
#include "Config.h"
#include "Log.h"
#include "Resolve.h"
#include "Util.h"

namespace NBCPP
{
	namespace
	{
		struct SimpleField
		{
			const char* key;
			float SimpleParams::*member;
		};
		const SimpleField kSimpleFields[] = {
			{ "Bounce", &SimpleParams::bounce },
			{ "UpDown", &SimpleParams::upDown },
			{ "SideToSide", &SimpleParams::sideToSide },
			{ "FrontBack", &SimpleParams::frontBack },
			{ "Rotation", &SimpleParams::rotation },
			{ "Stiffness", &SimpleParams::stiffness },
			{ "Damping", &SimpleParams::damping },
			{ "Range", &SimpleParams::range },
			{ "Spread", &SimpleParams::spread },
			{ "TipMovement", &SimpleParams::tipMovement },
			{ "Clothed", &SimpleParams::clothed },
			{ "LightArmor", &SimpleParams::lightArmor },
			{ "HeavyArmor", &SimpleParams::heavyArmor },
		};

		bool ParseMul(const std::string& s, float& out)
		{
			auto t = Util::Trim(s);
			if (!t.empty() && (t[0] == 'x' || t[0] == 'X')) {
				t.erase(0, 1);
			}
			float v{};
			if (!Util::ParseFloat(t, v)) {
				return false;
			}
			out = std::clamp(v, 0.0f, 20.0f);
			return true;
		}

		bool SplitKey(const std::string& key, std::string& a, std::string& p)
		{
			auto dot = key.rfind('.');  // node names may contain spaces but not dots; params never contain dots
			if (dot == std::string::npos || dot == 0 || dot + 1 >= key.size()) {
				return false;
			}
			a = Util::Trim(key.substr(0, dot));
			p = Util::Trim(key.substr(dot + 1));
			return !a.empty() && !p.empty();
		}
	}

	bool ParsePreset(const std::string& a_text, const std::string& a_fileName, const std::string& a_folderRegion, Preset& a_out, std::vector<std::string>& a_errors)
	{
		Preset p;
		p.name = Util::SafeName(std::filesystem::path(a_fileName).stem().string());
		p.region = Util::SafeName(a_folderRegion);

		std::istringstream iss(a_text);
		std::string line, section;
		int lineNo = 0;
		while (std::getline(iss, line)) {
			++lineNo;
			if (!line.empty() && line.back() == '\r') {
				line.pop_back();
			}
			if (lineNo == 1 && line.compare(0, 3, "\xEF\xBB\xBF") == 0) {
				line.erase(0, 3);
			}
			line = Util::Trim(line);
			if (line.empty() || line[0] == ';' || line[0] == '#') {
				continue;
			}
			if (line.front() == '[' && line.back() == ']') {
				section = Util::Trim(line.substr(1, line.size() - 2));
				continue;
			}
			auto eq = line.find('=');
			// "+=" / "-=" inside the value must not be taken as the key separator
			while (eq != std::string::npos && eq > 0 && (line[eq - 1] == '+' || line[eq - 1] == '-')) {
				eq = line.find('=', eq + 1);
			}
			if (eq == std::string::npos) {
				a_errors.push_back(std::format("{} line {}: no '='", a_fileName, lineNo));
				continue;
			}
			auto key = Util::Trim(line.substr(0, eq));
			auto value = Util::Trim(line.substr(eq + 1));
			// key/value split above uses the FIRST plain '=', so "a.b = +=0.2" works

			if (section.empty()) {
				if (Util::IEquals(key, "Region")) p.region = Util::SafeName(value);
				else if (Util::IEquals(key, "Name")) { auto n = Util::SafeName(value); if (!n.empty()) p.name = n; }
				else if (Util::IEquals(key, "Description")) p.description = value;
				else if (Util::IEquals(key, "Tags")) p.tags = value;
			} else if (Util::IEquals(section, "CBPC") || Util::IEquals(section, "Collision")) {
				std::string a, prm;
				Entry e;
				if (!SplitKey(key, a, prm) || !Resolve::ParseEntry(value, e)) {
					a_errors.push_back(std::format("{} line {}: '{} = {}'", a_fileName, lineNo, key, value));
					continue;
				}
				(Util::IEquals(section, "CBPC") ? p.cbpc : p.collision)[a][prm] = e;
			} else if (Util::IEquals(section, "Simple")) {
				bool found = false;
				if (Util::IEquals(key, "Sag") || Util::IEquals(key, "Lift")) {
					float v{};
					if (Util::ParseFloat(value, v)) {
						(Util::IEquals(key, "Sag") ? p.simple.sag : p.simple.lift) = std::clamp(v, -100.0f, 100.0f);
					} else {
						a_errors.push_back(std::format("{} line {}: '{} = {}'", a_fileName, lineNo, key, value));
					}
					continue;
				}
				if (Util::IEquals(key, "Mode")) {
					p.simple.onNormal = Util::IEquals(value, "normal");
					continue;
				}
				for (auto& f : kSimpleFields) {
					if (Util::IEquals(key, f.key)) {
						found = true;
						if (!ParseMul(value, p.simple.*(f.member))) {
							a_errors.push_back(std::format("{} line {}: '{} = {}'", a_fileName, lineNo, key, value));
						}
					}
				}
				if (!found) {
					a_errors.push_back(std::format("{} line {}: unknown simple slider '{}'", a_fileName, lineNo, key));
				}
			} else if (Util::IEquals(section, "SMP")) {
				if (key.find('.') != std::string::npos) {
					// per bone: "Gen01.mass = x1.2"
					std::string bone, prm;
					Entry e;
					if (!SplitKey(key, bone, prm) || !Resolve::ParseEntry(value, e)) {
						a_errors.push_back(std::format("{} line {}: '{} = {}'", a_fileName, lineNo, key, value));
						continue;
					}
					p.smpBones[bone][prm] = e;
					continue;
				}
				if (Util::IEquals(key, "Frozen")) {
					p.smp.frozen = Util::ParseBool(value, false);
					continue;
				}
				float v{};
				if (!ParseMul(value, v)) {
					a_errors.push_back(std::format("{} line {}: '{} = {}'", a_fileName, lineNo, key, value));
					continue;
				}
				if (Util::IEquals(key, "Weight")) p.smp.weight = v;
				else if (Util::IEquals(key, "Gravity")) p.smp.gravity = v;
				else if (Util::IEquals(key, "Damping")) p.smp.damping = std::max(v, 0.05f);
				else if (Util::IEquals(key, "Stiffness")) p.smp.stiffness = v;
				else if (Util::IEquals(key, "Range")) p.smp.range = v;
			}
			// unknown sections are ignored (newer versions may add some)
		}
		if (p.name.empty() || p.region.empty()) {
			a_errors.push_back(a_fileName + ": no valid name or region");
			return false;
		}
		a_out = std::move(p);
		return true;
	}

	std::string WritePreset(const Preset& a_preset, std::string_view a_marker)
	{
		std::ostringstream out;
		out << "# " << a_marker << " - preset (edit in game or here)\n";
		out << "# Values: 0.5 = absolute | +=0.2 / -=0.2 = relative to your base | x1.5 = factor of your base\n";
		out << "# Selectors: * = every part of the region, *L / *R = one side, *1 *2 *3 = chain bone, *0 = bones without number\n";
		out << "Format = 2\n";
		out << "Region = " << a_preset.region << "\n";
		out << "Name = " << a_preset.name << "\n";
		if (!a_preset.description.empty()) {
			out << "Description = " << a_preset.description << "\n";
		}
		if (!a_preset.tags.empty()) {
			out << "Tags = " << a_preset.tags << "\n";
		}
		out << "\n[CBPC]\n";
		for (auto& [a, params] : a_preset.cbpc) {
			for (auto& [p, e] : params) {
				out << a << "." << p << " = " << Resolve::FormatEntry(e) << "\n";
			}
		}
		out << "\n[Simple]\n";
		out << "# Mode = preset: sliders work on the values above | normal: sliders work on your installed values\n";
		out << "Mode = " << (a_preset.simple.onNormal ? "normal" : "preset") << "\n";
		for (auto& f : kSimpleFields) {
			out << f.key << " = " << Util::FormatFloat(a_preset.simple.*(f.member)) << "\n";
		}
		out << "# Sag / Lift are added to gravityBias / gravityCorrection (0 = unchanged)\n";
		out << "Sag = " << Util::FormatFloat(a_preset.simple.sag) << "\n";
		out << "Lift = " << Util::FormatFloat(a_preset.simple.lift) << "\n";
		const auto& s = a_preset.smp;
		out << "\n[SMP]\n";
		out << "Weight = " << Util::FormatFloat(s.weight) << "\n";
		out << "Gravity = " << Util::FormatFloat(s.gravity) << "\n";
		out << "Damping = " << Util::FormatFloat(s.damping) << "\n";
		out << "Stiffness = " << Util::FormatFloat(s.stiffness) << "\n";
		out << "Range = " << Util::FormatFloat(s.range) << "\n";
		out << "Frozen = " << (s.frozen ? "true" : "false") << "\n";
		if (!a_preset.smpBones.empty()) {
			out << "# per bone: <bone>.<parameter> = value (bone = part of the SMP bone name, e.g. Gen01, or * for every bone of the region)\n";
		}
		for (auto& [b, params] : a_preset.smpBones) {
			for (auto& [prm, e] : params) {
				out << b << "." << prm << " = " << Resolve::FormatNum(e.w100) << "\n";
			}
		}
		out << "\n[Collision]\n";
		for (auto& [a, params] : a_preset.collision) {
			for (auto& [p, e] : params) {
				out << a << "." << p << " = " << Resolve::FormatEntry(e) << "\n";
			}
		}
		return out.str();
	}

	std::filesystem::path UserPresetPath(const std::string& a_region, const std::string& a_name)
	{
		return kUserPresetDir / Util::SafeName(a_region) / (Util::SafeName(a_name) + ".txt");
	}

	PresetLibrary& PresetLibrary::Get()
	{
		static PresetLibrary instance;
		return instance;
	}

	void PresetLibrary::LoadDir(const std::filesystem::path& a_dir, bool a_user)
	{
		std::error_code ec;
		if (!std::filesystem::exists(a_dir, ec)) {
			return;
		}
		std::vector<std::filesystem::path> files;
		for (std::filesystem::recursive_directory_iterator it(a_dir, ec), end; !ec && it != end; it.increment(ec)) {
			std::error_code ec2;
			if (it->is_regular_file(ec2) && Util::IEquals(it->path().extension().string(), ".txt")) {
				files.push_back(it->path());
			}
		}
		if (ec) {
			Log::Issue(Log::Code::E015_DirectoryError, std::format("reading {}: {}", a_dir.string(), ec.message()));
		}
		std::sort(files.begin(), files.end());
		for (auto& path : files) {
			std::string text;
			if (!Util::ReadText(path, text)) {
				Log::Issue(Log::Code::E004_PresetParse, "cannot open " + path.string() + " (new file while the game runs? restart the game)");
				continue;
			}
			Preset p;
			std::vector<std::string> errors;
			const bool ok = ParsePreset(text, path.filename().string(), path.parent_path().filename().string(), p, errors);
			for (auto& e : errors) {
				Log::Issue(Log::Code::E004_PresetParse, e);
			}
			if (!ok) {
				continue;
			}
			if (auto r = Config().FindRegion(p.region)) {
				p.region = r->name;  // folder "breasts" -> region "Breasts"
			} else {
				Log::Issue(Log::Code::W104_RegionMissing, std::format("{}: region '{}' is not defined - preset loaded but cannot be assigned", path.filename().string(), p.region));
			}
			p.builtin = !a_user;
			p.user = a_user;
			++loadedFiles;
			if (!a_user) {
				shipped[p.region][p.name] = p;
				presets[p.region][p.name] = p;
			} else {
				p.builtin = shipped[p.region].count(p.name) > 0;
				presets[p.region][p.name] = p;
			}
		}
	}

	void PresetLibrary::Load()
	{
		presets.clear();
		shipped.clear();
		loadedFiles = 0;
		NBCPP_TRY_BEGIN
		LoadDir(kPresetDir, false);
		LoadDir(kUserPresetDir, true);
		NBCPP_TRY_END("PresetLibrary::Load")
		for (auto& r : Config().regions) {
			presets[r.name];
		}
		Log::Info(std::format("Presets: {} files loaded", loadedFiles));
	}

	const Preset* PresetLibrary::Find(const std::string& a_region, const std::string& a_name) const
	{
		auto r = presets.find(a_region);
		if (r == presets.end()) {
			return nullptr;
		}
		auto p = r->second.find(a_name);
		return p == r->second.end() ? nullptr : &p->second;
	}

	std::vector<std::string> PresetLibrary::Names(const std::string& a_region) const
	{
		std::vector<std::string> out;
		if (auto r = presets.find(a_region); r != presets.end()) {
			for (auto& [n, _] : r->second) {
				out.push_back(n);
			}
		}
		return out;
	}

	int PresetLibrary::Count() const
	{
		int n = 0;
		for (auto& [_, m] : presets) {
			n += static_cast<int>(m.size());
		}
		return n;
	}

	bool PresetLibrary::SaveUser(const Preset& a_preset, std::string& a_msg)
	{
		auto path = UserPresetPath(a_preset.region, a_preset.name);
		if (!Util::IsOursOrMissing(path, kUserMarker)) {
			a_msg = path.string() + " exists and was not made by NBCPP - not overwritten";
			Log::Issue(Log::Code::E002_FileNotOwned, a_msg);
			return false;
		}
		std::string err;
		if (!Util::WriteTextAtomic(path, WritePreset(a_preset, kUserMarker), err)) {
			a_msg = "save failed: " + err;
			Log::Issue(Log::Code::E013_PresetSaveFailed, a_msg);
			return false;
		}
		auto& stored = presets[a_preset.region][a_preset.name];
		stored = a_preset;
		stored.user = true;
		stored.builtin = shipped[a_preset.region].count(a_preset.name) > 0;
		a_msg = "Saved " + path.filename().string();
		Log::Info("Saved preset " + path.string());
		return true;
	}

	bool PresetLibrary::DeleteUser(const std::string& a_region, const std::string& a_name, std::string& a_msg)
	{
		auto path = UserPresetPath(a_region, a_name);
		std::error_code ec;
		if (std::filesystem::exists(path, ec)) {
			if (!Util::IsOursOrMissing(path, kUserMarker)) {
				a_msg = path.string() + " was not made by NBCPP - not deleted";
				Log::Issue(Log::Code::E002_FileNotOwned, a_msg);
				return false;
			}
			std::filesystem::remove(path, ec);
			if (ec) {
				a_msg = "delete failed: " + ec.message();
				Log::Issue(Log::Code::E003_WriteFailed, a_msg);
				return false;
			}
		}
		if (shipped[a_region].count(a_name)) {
			presets[a_region][a_name] = shipped[a_region][a_name];
			a_msg = "Restored the shipped version of " + a_name;
		} else {
			presets[a_region].erase(a_name);
			a_msg = "Deleted preset " + a_name;
		}
		Log::Info(a_msg);
		return true;
	}
}
