#include "Config.h"
#include "Backup.h"
#include "Log.h"
#include "Util.h"

namespace NBCPP
{
	namespace
	{
		Settings g_settings;
		std::vector<Region> g_userRegions;  // [Region.*] sections from Settings.ini (kept when saving)
		std::vector<Util::IniEntry> g_userLists;  // [Standard] / [Looks] lines from Settings.ini (kept when saving)

		std::vector<Region> DefaultRegions()
		{
			return {
				{ "Breasts",
					{ "LBreast", "RBreast", "Breast", "ExtraBreast1L", "ExtraBreast2L", "ExtraBreast3L", "ExtraBreast1R", "ExtraBreast2R", "ExtraBreast3R" },
					{ "Breast" }, { "Breast" }, { "Breast" } },
				{ "Butt", { "Butt", "LButt", "RButt" }, { "Butt" }, { "Butt" }, { "Butt" } },
				{ "Belly", { "Belly" }, { "Belly" }, { "Belly" }, { "Belly", "Spine1" } },
				{ "Legs", { "FrontThigh", "RearThigh", "RearCalf" }, { "Thigh", "Calf" }, { "FrontThigh", "RearThigh", "RearCalf" }, { "Thigh", "Calf", "Foot" } },
				{ "Genitals",
					{ "UBEPS01", "UBEPS02", "UBEPS03", "UBEPS04", "UBEPS05", "UBEPS06", "NSOS01", "NSOS02", "NSOS03", "NSOS04", "NSOS05", "NSOS06", "SOS01", "SOS02", "SOS03", "SOS04", "SOS05", "SOS06", "SOSScrotum" },
					{ "SOS", "UBEPS", "Genital", "Scrot" }, { "Genitals" }, { "Genitals" }, "Hard / erect (CBPC)", "Soft (SMP)" },
				{ "Vagina", {}, { "Vagina", "Pussy", "Clit", "Labia", "Anus", "Anal" }, { "Vagina", "Pussy", "Clitoral", "Anus" }, { "Pussy", "Clitoral", "Vagina", "Anal", "Pelvis" } },
				{ "Hands", {}, {}, {}, { "Hand", "Finger", "Forearm", "UpperArm", "WandNode" } },
			};
		}

		const std::vector<std::string> kDefaultParams{
			"amplitude", "linearX", "linearY", "linearZ", "rotationalX", "rotationalY", "rotationalZ",
			"stiffness", "stiffness2", "damping", "maxoffset",
			"Xmaxoffset", "Xminoffset", "Ymaxoffset", "Yminoffset", "Zmaxoffset", "Zminoffset",
			"timetick", "timeStep", "gravityBias", "gravityCorrection",
			"linearXspreadforceZ", "linearZspreadforceX",
			"breastClothedAmplitude", "breastLightArmoredAmplitude", "breastHeavyArmoredAmplitude"
		};

		bool ListContainsI(const std::vector<std::string>& list, const std::string& v)
		{
			return std::any_of(list.begin(), list.end(), [&](const std::string& s) { return Util::IEquals(s, v); });
		}

		const Region* ByKeyword(const std::vector<Region>& regions, const std::string& name, std::vector<std::string> Region::*field)
		{
			for (auto& r : regions) {
				for (auto& k : r.*field) {
					if (Util::IContains(name, k)) {
						return &r;
					}
				}
			}
			return nullptr;
		}

		void ApplyEntries(Settings& s, const std::vector<Util::IniEntry>& entries, std::vector<Region>& regionsOut, std::vector<std::string>& orderOut)
		{
			auto f = [](const std::string& v, float def) {
				float x{};
				return Util::ParseFloat(v, x) ? x : def;
			};
			for (auto& e : entries) {
				const auto& k = e.key;
				if (Util::IEquals(e.section, "General")) {
					if (Util::IEquals(k, "Enabled")) s.enabled = Util::ParseBool(e.value, true);
					else if (Util::IEquals(k, "Priority")) s.priority = std::clamp(static_cast<int>(f(e.value, 100)), 0, 100000);
					else if (Util::IEquals(k, "RulePriority")) s.rulePriority = std::clamp(static_cast<int>(f(e.value, 60)), 0, 100000);
					else if (Util::IEquals(k, "DebugLog")) s.debugLog = Util::ParseBool(e.value, false);
					else if (Util::IEquals(k, "DisableHotkey")) s.disableHotkey = static_cast<std::uint32_t>(std::clamp(f(e.value, 0), 0.0f, 255.0f));
				} else if (Util::IEquals(e.section, "UI")) {
					if (Util::IEquals(k, "ShowAdvanced")) s.showAdvanced = Util::ParseBool(e.value, false);
					else if (Util::IEquals(k, "MenuStyle")) s.newMenu = !Util::IEquals(Util::Trim(e.value), "Classic");
					else if (Util::IEquals(k, "PresetList")) s.allShipped = Util::IEquals(Util::Trim(e.value), "All");
					else if (Util::IEquals(k, "LivePanelHotkey")) s.liveHotkey = static_cast<std::uint32_t>(std::clamp(f(e.value, 0), 0.0f, 255.0f));
					else if (Util::IEquals(k, "LiveMouseKey")) s.liveMouseKey = static_cast<std::uint32_t>(std::clamp(f(e.value, 56), 0.0f, 255.0f));
				} else if (Util::IEquals(e.section, "OtherPhysicsMods")) {
					if (Util::IEquals(k, "StepAside")) s.yieldOn = Util::ParseBool(e.value, true);
				} else if (Util::IEquals(e.section, "Standard")) {
					auto list = Util::SplitList(e.value);
					std::vector<std::string> clean;
					for (auto& x : list) {
						auto t = Util::Trim(x);
						if (!t.empty() && clean.size() < 9) {
							clean.push_back(t);
						}
					}
					s.standard[Util::Trim(k)] = clean;
				} else if (Util::IEquals(e.section, "Looks")) {
					Settings::Look look;
					look.name = Util::Trim(k);
					for (auto& part : Util::SplitList(e.value)) {
						auto colon = part.find(':');
						if (colon == std::string::npos) {
							continue;
						}
						auto region = Util::Trim(part.substr(0, colon));
						auto names = part.substr(colon + 1);
						auto gt = names.find('>');
						auto lo = Util::Trim(gt == std::string::npos ? names : names.substr(0, gt));
						auto hi = gt == std::string::npos ? lo : Util::Trim(names.substr(gt + 1));
						if (!region.empty() && !lo.empty()) {
							look.parts.push_back({ region, { lo, hi.empty() ? lo : hi } });
						}
					}
					if (look.name.empty()) {
						continue;
					}
					auto it = std::find_if(s.looks.begin(), s.looks.end(), [&](const Settings::Look& l) { return Util::IEquals(l.name, look.name); });
					if (it != s.looks.end()) {
						*it = look;  // Settings.ini wins over NBCPP.ini
					} else {
						s.looks.push_back(look);
					}
				} else if (Util::IEquals(e.section, "Live")) {
					if (Util::IEquals(k, "AutoApplyWhileEditing")) s.autoApply = Util::ParseBool(e.value, false);
					else if (Util::IEquals(k, "AutoApplyDelayMs")) s.autoApplyDelayMs = std::clamp(static_cast<int>(f(e.value, 750)), 200, 10000);
				} else if (Util::IEquals(e.section, "SMP")) {
					if (Util::IEquals(k, "Enabled")) s.smpEnabled = Util::ParseBool(e.value, true);
					else if (Util::IEquals(k, "AutoApply")) s.smpAutoApply = Util::ParseBool(e.value, true);
					else if (Util::IEquals(k, "ApplyDelaySeconds")) s.smpApplyDelaySeconds = std::clamp(f(e.value, 12), 1.0f, 120.0f);
					else if (Util::IEquals(k, "SkipGenitalsWhenSPS")) s.smpSkipGenitalsWithSPS = Util::ParseBool(e.value, true);
				} else if (Util::IEquals(e.section, "Collision")) {
					if (Util::IEquals(k, "Enabled")) s.collisionEnabled = Util::ParseBool(e.value, true);
					else if (Util::IEquals(k, "Priority")) s.collisionPriority = std::clamp(static_cast<int>(f(e.value, 1000)), 0, 1000000);
				} else if (Util::IEquals(e.section, "Rules")) {
					if (Util::IEquals(k, "Enabled")) s.rulesEnabled = Util::ParseBool(e.value, true);
					else if (Util::IEquals(k, "BodyMorphRules")) s.bodyMorphRules = Util::ParseBool(e.value, true);
					else if (Util::IEquals(k, "RuntimeRuleDelaySeconds")) s.runtimeRuleDelaySeconds = std::clamp(f(e.value, 10), 2.0f, 300.0f);
				} else if (Util::IEquals(e.section, "Output")) {
					if (Util::IEquals(k, "Folder")) s.outputFolder = Util::Trim(e.value);
				} else if (Util::IEquals(e.section, "Lab")) {
					if (Util::IEquals(k, "KeepLive")) s.labKeepLive = Util::ParseBool(e.value, true);
					else if (Util::IEquals(k, "InvertUpDown")) s.labInvertUpDown = Util::ParseBool(e.value, false);
					else if (Util::IEquals(k, "Watchdog")) s.labWatchdog = Util::ParseBool(e.value, true);
				} else if (Util::IEquals(e.section, "Editor")) {
					if (Util::IEquals(k, "Parameters")) {
						auto list = Util::SplitList(e.value);
						if (!list.empty()) s.paramList = list;
					}
				} else if (Util::IStartsWith(e.section, "Region.")) {
					auto name = Util::SafeName(e.section.substr(7));
					if (name.empty()) {
						continue;
					}
					auto it = std::find_if(regionsOut.begin(), regionsOut.end(), [&](const Region& r) { return Util::IEquals(r.name, name); });
					if (it == regionsOut.end()) {
						regionsOut.push_back({});
						regionsOut.back().name = name;
						orderOut.push_back(name);
						it = regionsOut.end() - 1;
					}
					if (Util::IEquals(k, "CBPCAliases")) it->cbpcAliases = Util::SplitList(e.value);
					else if (Util::IEquals(k, "CBPCKeywords")) it->cbpcKeywords = Util::SplitList(e.value);
					else if (Util::IEquals(k, "SMPBones")) it->smpKeywords = Util::SplitList(e.value);
					else if (Util::IEquals(k, "CollisionNodes")) it->collisionNodes = Util::SplitList(e.value);
					else if (Util::IEquals(k, "CBPCLabel")) it->cbpcLabel = e.value;
					else if (Util::IEquals(k, "SMPLabel")) it->smpLabel = e.value;
				}
			}
		}

		std::string Join(const std::vector<std::string>& v)
		{
			std::string out;
			for (auto& s : v) {
				out += (out.empty() ? "" : ", ") + s;
			}
			return out;
		}
	}

	Settings& Config() { return g_settings; }

	const Region* Settings::FindRegion(const std::string& a_name) const
	{
		for (auto& r : regions) {
			if (Util::IEquals(r.name, a_name)) {
				return &r;
			}
		}
		return nullptr;
	}

	const Region* Settings::RegionForAlias(const std::string& a_alias) const
	{
		for (auto& r : regions) {
			if (ListContainsI(r.cbpcAliases, a_alias)) {
				return &r;
			}
		}
		return ByKeyword(regions, a_alias, &Region::cbpcKeywords);
	}

	std::vector<std::string> Settings::StandardFor(const std::string& a_region, const std::vector<std::string>& a_all) const
	{
		std::vector<std::string> out;
		for (auto& [region, list] : standard) {
			if (!Util::IEquals(region, a_region)) {
				continue;
			}
			for (auto& n : list) {
				// only presets that exist (a renamed / removed preset simply drops out)
				for (auto& x : a_all) {
					if (Util::IEquals(x, n) && std::find(out.begin(), out.end(), x) == out.end()) {
						out.push_back(x);
					}
				}
			}
		}
		if (out.empty()) {
			for (auto& x : a_all) {
				if (out.size() >= 9) {
					break;
				}
				out.push_back(x);
			}
		}
		return out;
	}

	const Region* Settings::RegionForBone(const std::string& a_bone) const
	{
		return ByKeyword(regions, a_bone, &Region::smpKeywords);
	}

	const Region* Settings::RegionForCollisionNode(const std::string& a_node) const
	{
		return ByKeyword(regions, a_node, &Region::collisionNodes);
	}

	void LoadConfig()
	{
		Settings s;
		s.paramList = kDefaultParams;

		bool shippedOpened = false;
		auto shipped = Util::ParseIni(kPluginDir / "NBCPP.ini", &shippedOpened);
		std::vector<Region> shippedRegions;
		std::vector<std::string> order;
		ApplyEntries(s, shipped, shippedRegions, order);
		if (shippedRegions.empty()) {
			shippedRegions = DefaultRegions();
		}

		bool userOpened = false;
		auto user = Util::ParseIni(kUserSettingsFile, &userOpened);
		std::vector<Region> userRegions;
		std::vector<std::string> userOrder;
		ApplyEntries(s, user, userRegions, userOrder);
		g_userRegions = userRegions;
		g_userLists.clear();
		for (auto& e : user) {
			if (Util::IEquals(e.section, "Standard") || Util::IEquals(e.section, "Looks")) {
				g_userLists.push_back(e);
			}
		}

		// user regions replace shipped regions with the same name, or are added
		s.regions = shippedRegions;
		for (auto& ur : userRegions) {
			auto it = std::find_if(s.regions.begin(), s.regions.end(), [&](const Region& r) { return Util::IEquals(r.name, ur.name); });
			if (it != s.regions.end()) {
				*it = ur;
			} else {
				s.regions.push_back(ur);
			}
		}

		g_settings = std::move(s);
		Log::Init(g_settings.debugLog);
		Log::Info(std::format("Config: NBCPP.ini {}, Settings.ini {}, {} regions, enabled {}, priority {}/{} (rules), collision {}, SMP {}, rules {}",
			shippedOpened ? "found" : "missing (built-in defaults)", userOpened ? "found" : "not created yet",
			g_settings.regions.size(), g_settings.enabled, g_settings.priority, g_settings.rulePriority,
			g_settings.collisionEnabled, g_settings.smpEnabled, g_settings.rulesEnabled));
	}

	bool SaveUserSettings(std::string& a_msg)
	{
		if (!Util::IsOursOrMissing(kUserSettingsFile, kUserMarker)) {
			a_msg = "Settings.ini exists but was not made by NBCPP - not overwritten";
			Log::Issue(Log::Code::E002_FileNotOwned, a_msg);
			return false;
		}
		const auto& s = g_settings;
		std::ostringstream out;
		out << "; " << kUserMarker << " - your NBCPP settings. They override NBCPP.ini and survive mod updates.\n";
		out << "; You may edit this file; NBCPP rewrites it when you change settings in the menu.\n\n";
		out << "[General]\n";
		out << "Enabled = " << (s.enabled ? "true" : "false") << "\n";
		out << "Priority = " << s.priority << "\n";
		out << "RulePriority = " << s.rulePriority << "\n";
		out << "DebugLog = " << (s.debugLog ? "true" : "false") << "\n";
		out << "; DirectX scan code (0 = unbound). Example: 0x57 = F11 -> write 87\n";
		out << "DisableHotkey = " << s.disableHotkey << "\n\n";
		out << "[UI]\n";
		out << "; false = the menu only shows the basics, true = every setting\n";
		out << "ShowAdvanced = " << (s.showAdvanced ? "true" : "false") << "\n";
		out << "; New = grouped pages (1.8), Classic = the old tab list\n";
		out << "MenuStyle = " << (s.newMenu ? "New" : "Classic") << "\n";
		out << "; Standard = max 9 presets per body part in lists, All = every shipped preset\n";
		out << "PresetList = " << (s.allShipped ? "All" : "Standard") << "\n";
		out << "; live preview panel: open/close key and the key you hold for the mouse (DirectX scan codes, 0 = none / always)\n";
		out << "LivePanelHotkey = " << s.liveHotkey << "\n";
		out << "LiveMouseKey = " << s.liveMouseKey << "\n\n";
		out << "[OtherPhysicsMods]\n";
		out << "; true = NBCPP steps aside for body parts another physics mod takes over (NBCPP/Yield/*.ini or an SKSE message)\n";
		out << "StepAside = " << (s.yieldOn ? "true" : "false") << "\n\n";
		out << "[Live]\n";
		out << "AutoApplyWhileEditing = " << (s.autoApply ? "true" : "false") << "\n";
		out << "AutoApplyDelayMs = " << s.autoApplyDelayMs << "\n\n";
		out << "[SMP]\n";
		out << "Enabled = " << (s.smpEnabled ? "true" : "false") << "\n";
		out << "AutoApply = " << (s.smpAutoApply ? "true" : "false") << "\n";
		out << "ApplyDelaySeconds = " << Util::FormatFloat(s.smpApplyDelaySeconds) << "\n";
		out << "SkipGenitalsWhenSPS = " << (s.smpSkipGenitalsWithSPS ? "true" : "false") << "\n\n";
		out << "[Collision]\n";
		out << "Enabled = " << (s.collisionEnabled ? "true" : "false") << "\n";
		out << "Priority = " << s.collisionPriority << "\n\n";
		out << "[Rules]\n";
		out << "Enabled = " << (s.rulesEnabled ? "true" : "false") << "\n";
		out << "BodyMorphRules = " << (s.bodyMorphRules ? "true" : "false") << "\n";
		out << "RuntimeRuleDelaySeconds = " << Util::FormatFloat(s.runtimeRuleDelaySeconds) << "\n\n";
		out << "[Output]\n";
		out << "; Absolute path of an EMPTY mod folder, e.g. S:\\MO2portable\\mods\\NBCPP Output (put that mod at the bottom of MO2's left list)\n";
		out << "Folder = " << s.outputFolder << "\n\n";
		out << "[Lab]\n";
		out << "KeepLive = " << (s.labKeepLive ? "true" : "false") << "\n";
		out << "InvertUpDown = " << (s.labInvertUpDown ? "true" : "false") << "\n";
		out << "Watchdog = " << (s.labWatchdog ? "true" : "false") << "\n";
		for (const char* sec : { "Standard", "Looks" }) {
			bool head = false;
			for (auto& e : g_userLists) {
				if (!Util::IEquals(e.section, sec)) {
					continue;
				}
				if (!head) {
					out << "\n[" << sec << "]\n";
					head = true;
				}
				out << e.key << " = " << e.value << "\n";
			}
		}
		for (auto& r : g_userRegions) {
			out << "\n[Region." << r.name << "]\n";
			out << "CBPCAliases = " << Join(r.cbpcAliases) << "\n";
			out << "CBPCKeywords = " << Join(r.cbpcKeywords) << "\n";
			out << "SMPBones = " << Join(r.smpKeywords) << "\n";
			out << "CollisionNodes = " << Join(r.collisionNodes) << "\n";
			if (!r.cbpcLabel.empty()) {
				out << "CBPCLabel = " << r.cbpcLabel << "\n";
			}
			if (!r.smpLabel.empty()) {
				out << "SMPLabel = " << r.smpLabel << "\n";
			}
		}
		std::string err;
		if (!Util::WriteTextAtomic(kUserSettingsFile, out.str(), err)) {
			a_msg = "Settings.ini: " + err;
			Log::Issue(Log::Code::E003_WriteFailed, a_msg);
			return false;
		}
		a_msg = "Settings saved.";
		Log::Init(s.debugLog);
		Backup::Request(Backup::Trigger::Settings, "settings");
		return true;
	}
}
