#include "UI.h"
#include "Apply.h"
#include "Backup.h"
#include "Distribute.h"
#include "Engines.h"
#include "Notify.h"
#include "Perf.h"
#include "CBPCApi.h"
#include "CbpcData.h"
#include "Config.h"
#include "Data.h"
#include "Game.h"
#include "Inspect.h"
#include "Log.h"
#include "Resolve.h"
#include "SMP.h"
#include "SmpXml.h"
#include "Util.h"

#include "SKSEMenuFramework.h"

namespace NBCPP::UI
{
	namespace
	{
		using namespace ImGuiMCP;

		constexpr const char* kNone = "(none)";
		const ImVec4 kYellow{ 1.0f, 0.8f, 0.2f, 1.0f };
		const ImVec4 kRed{ 1.0f, 0.4f, 0.4f, 1.0f };
		const ImVec4 kGreen{ 0.45f, 1.0f, 0.45f, 1.0f };
		const ImVec4 kGrey{ 0.6f, 0.6f, 0.6f, 1.0f };

		std::string g_status;

		// ------------------------------------------------------------ help texts (NBCPP/Help/*.txt)
		std::map<std::string, std::string> g_paramHelp;  // lower case param -> text
		std::vector<std::string> g_guide;
		std::vector<std::string> g_guideFull;  // GuideFull.txt: every detail (Help > Full guide)
		bool g_helpLoaded{ false };

		void LoadHelp()
		{
			g_helpLoaded = true;
			g_paramHelp.clear();
			g_guide.clear();
			std::ifstream f(kHelpDir / "Parameters.txt");
			std::string line;
			while (std::getline(f, line)) {
				line = Util::Trim(line);
				if (line.empty() || line[0] == '#' || line[0] == ';') {
					continue;
				}
				auto eq = line.find('=');
				if (eq != std::string::npos) {
					g_paramHelp[Util::Lower(Util::Trim(line.substr(0, eq)))] = Util::Trim(line.substr(eq + 1));
				}
			}
			std::ifstream g(kHelpDir / "Guide.txt");
			while (std::getline(g, line)) {
				if (!line.empty() && line.back() == '\r') {
					line.pop_back();
				}
				g_guide.push_back(line);
			}
			g_guideFull.clear();
			std::ifstream gf(kHelpDir / "GuideFull.txt");
			while (std::getline(gf, line)) {
				if (!line.empty() && line.back() == '\r') {
					line.pop_back();
				}
				g_guideFull.push_back(line);
			}
		}

		void RenderGuideLines(const std::vector<std::string>& a_lines)
		{
			for (auto& l : a_lines) {
				if (l.rfind("# ", 0) == 0) {
					SeparatorText(l.substr(2).c_str());
				} else if (l.rfind("- ", 0) == 0) {
					BulletText("%s", l.substr(2).c_str());
				} else if (l.empty()) {
					Spacing();
				} else {
					TextWrapped("%s", l.c_str());
				}
			}
		}

		std::string ParamHelp(const std::string& a_param)
		{
			auto l = Util::Lower(a_param);
			if (auto it = g_paramHelp.find(l); it != g_paramHelp.end()) {
				return it->second;
			}
			// "linearX" -> "linear*", "Xmaxoffset" -> "*maxoffset"
			for (std::size_t i = 0; i < a_param.size(); ++i) {
				char c = a_param[i];
				if (c == 'X' || c == 'Y' || c == 'Z') {
					auto g = Util::Lower(a_param.substr(0, i) + "*" + a_param.substr(i + 1));
					if (auto it = g_paramHelp.find(g); it != g_paramHelp.end()) {
						return it->second + "  (" + std::string(1, c) + " = " + (c == 'X' ? "side to side" : c == 'Y' ? "front / back" : "up / down") + ")";
					}
				}
			}
			return {};
		}

		void TextS(const std::string& s) { TextUnformatted(s.c_str()); }

		void Tip(const std::string& text)
		{
			if (!text.empty() && IsItemHovered()) {
				SetTooltip("%s", text.c_str());
			}
		}

		void HelpMarker(const std::string& text)
		{
			SameLine();
			TextDisabled("(?)");
			Tip(text);
		}

		void EnsureLoaded()
		{
			if (!g_helpLoaded) {
				LoadHelp();
			}
		}

		std::string Summary(const std::map<std::string, std::string>& a_regions)
		{
			std::string s;
			for (auto& [region, preset] : a_regions) {
				s += (s.empty() ? "" : ", ") + region + ": " + preset;
			}
			return s;
		}

		void RequestReload()
		{
			if (auto task = SKSE::GetTaskInterface()) {
				task->AddTask([]() {
					Store::Get().LoadAll();
					SMP::ScanFiles();
					Apply::ApplyAll(true);
				});
			}
			g_helpLoaded = false;
			g_status = "Reloading all NBCPP files...";
		}

		// ------------------------------------------------------------ apply bar
		void RenderApplyBar()
		{
			auto& store = Store::Get();
			SeparatorText("Apply");
			if (!Config().enabled) {
				TextColored(kYellow, "NBCPP is OFF (Settings tab) - nothing is applied, everybody has normal physics.");
			}
			if (store.dirty) {
				TextColored(kYellow, "You have NPC changes that are not applied yet.");
			}
			if (Button("Apply")) {
				Apply::Request(0.0f);
				g_status = "Applying...";
			}
			Tip("Saves the NPC list, writes NBCPP's CBPC files, asks CBPC to reload and updates SMP of loaded NPCs.");
			SameLine();
			if (Button("Undo (reload from disk)")) {
				RequestReload();
			}
			Tip("Discards changes that are not saved and reads every NBCPP file again.");
			auto last = Apply::LastStatus();
			if (!g_status.empty()) {
				TextWrapped("%s", g_status.c_str());
			}
			TextDisabled("Last apply: %s", last.c_str());
			if (Log::ErrorCount() > 0) {
				TextColored(kRed, "%d error(s) - see the Settings tab.", Log::ErrorCount());
			}
		}

		// ------------------------------------------------------------ NPC picking (shared by NPC + Troubleshoot: Inspect Body Physics tab)
		Game::ActorInfo g_target;
		bool g_hasTarget{ false };
		int g_pendingPick{ 0 };  // 1 player, 2 console
		std::uint64_t g_pendingGen{ 0 };
		bool g_firstRefresh{ true };

		void RenderNpcPicker(const char* a_id)
		{
			auto& store = Store::Get();
			if (g_firstRefresh) {
				g_firstRefresh = false;
				Game::RequestRefresh();
			}
			auto snap = Game::GetSnapshot();
			if (g_pendingPick != 0 && snap.generation > g_pendingGen) {
				if (g_pendingPick == 1) {
					g_target = snap.player;
					g_hasTarget = !g_target.key.empty();
				} else if (!snap.console.key.empty()) {
					g_target = snap.console;
					g_hasTarget = true;
				} else {
					g_status = "No NPC selected in the console. Open the console (~), click an NPC and try again.";
				}
				g_pendingPick = 0;
			}
			if (Button("Player")) {
				g_pendingPick = 1;
				g_pendingGen = snap.generation;
				Game::RequestRefresh();
			}
			SameLine();
			if (Button("Console selection")) {
				g_pendingPick = 2;
				g_pendingGen = snap.generation;
				Game::RequestRefresh();
			}
			Tip("Open the console (~), click an NPC, close the console, then press this.");
			SameLine();
			if (Button("Refresh list")) {
				Game::RequestRefresh();
			}
			if (BeginChild(a_id, ImVec2{ 0.0f, 150.0f })) {
				if (snap.nearby.empty()) {
					TextDisabled("No NPCs found. Press 'Refresh list'.");
				}
				for (auto& a : snap.nearby) {
					std::string tag;
					if (auto it = store.npcs.find(a.key); it != store.npcs.end()) {
						tag = "   [" + Summary(it->second.regions) + "]";
					}
					auto label = std::format("{}{}##{}", a.name, tag, a.key);
					if (Selectable(label.c_str(), g_hasTarget && g_target.key == a.key)) {
						g_target = a;
						g_hasTarget = true;
					}
				}
			}
			EndChild();
		}

		bool SimpleSliders(SimpleParams& s, bool a_forNpc);
		bool SmpSliders(SmpParams& s);
		std::string CbpcLabel(const std::string& a_region);
		std::string SmpLabel(const std::string& a_region);

		// ------------------------------------------------------------ NPC tab
		void __stdcall RenderNpcs()
		{
			NBCPP_TRY_BEGIN
			auto& store = Store::Get();
			std::lock_guard g(store.lock);
			EnsureLoaded();
			auto& lib = PresetLibrary::Get();

			SeparatorText("1. Choose an NPC");
			RenderNpcPicker("nbcpp_nearby");

			SeparatorText("2. Presets per body region");
			if (!g_hasTarget) {
				TextDisabled("No NPC selected yet.");
			} else {
				TextS("NPC: " + g_target.name);
				SameLine();
				TextDisabled("(%s)", g_target.key.c_str());
				if (Futa::IsFuta(g_target.key)) {
					SameLine();
					TextColored(ImVec4{ 0.85f, 0.6f, 1.0f, 1.0f }, "(futa)");
					if (IsItemHovered()) {
						SetTooltip("Female with schlong bones: Schlong (Genitals) presets work on her. Rules and Quick distribute groups can filter futa.");
					}
				}
				if (Store::IsRuntimeKey(g_target.key)) {
					TextColored(kYellow, "Spawned NPC: an assignment only works in the current save.");
				}
				TextDisabled("(none) = not assigned: rules (Advanced Distribute Preset Rules tab) or your normal physics decide.");
				// which engine moves each region right now (checked in the background, refreshed every 10 s)
				const auto engines = Inspect::EnginesFor(g_target.key, 10.0f);
				const bool adv = UI::AdvancedOn();
				for (auto& region : Config().regions) {
					PushID(region.name.c_str());
					auto it = store.npcs.find(g_target.key);  // looked up again: Assign below may change the map
					std::string current;
					if (it != store.npcs.end()) {
						if (auto r = it->second.regions.find(region.name); r != it->second.regions.end()) {
							current = r->second;
						}
					}
					SetNextItemWidth(260.0f);
					if (BeginCombo((RegionLabel(region.name) + "##preset").c_str(), current.empty() ? kNone : current.c_str())) {
						if (Selectable(kNone, current.empty())) {
							store.Assign(g_target.key, g_target.name, region.name, "");
							Apply::NotifyEdited();
						}
						for (auto& name : lib.Names(region.name)) {
							if (Selectable(name.c_str(), name == current)) {
								store.Assign(g_target.key, g_target.name, region.name, name);
								Apply::NotifyEdited();
							}
							if (auto p = lib.Find(region.name, name); p && !p->description.empty()) {
								Tip(p->description);
							}
						}
						EndCombo();
					}
					if (!current.empty() && !lib.Find(region.name, current)) {
						SameLine();
						TextColored(kYellow, "preset missing");
					}
					{
						SameLine();
						std::string eng = "checking...";
						if (engines) {
							auto e = engines->find(region.name);
							eng = e != engines->end() ? e->second : "none";
						}
						const ImVec4 col = eng == "CBPC" ? ImVec4{ 0.55f, 0.75f, 1.0f, 1.0f } : eng == "SMP" ? ImVec4{ 0.45f, 1.0f, 0.45f, 1.0f } :
						                   eng == "CBPC + SMP" ? kYellow : ImVec4{ 0.6f, 0.6f, 0.6f, 1.0f };
						TextColored(col, "(Current: %s)", eng.c_str());
						if (IsItemHovered()) {
							SetTooltip("%s", eng == "CBPC" ? "CBPC moves this region now: the [CBPC] part of the preset counts." :
							                 eng == "SMP" ? "SMP moves this region now: the [SMP] part of the preset counts." :
							                 eng == "CBPC + SMP" ? "Both move this region: both parts of the preset count. If it twitches they fight (Troubleshoot: Inspect Body Physics tab)." :
							                 eng == "none" ? "Nothing moves this region on this character (no CBPC nodes, no SMP bones)." :
							                                 "Checking which engine moves this region...");
						}
						// 1.5: engine per region
						const auto blocked = Engine::Blocked(region.name);
						int mode = Engine::Get(g_target.key, region.name);
						if (!adv) {
							// simple view: no engine / SMP-preset pickers; only show a setting that is not the default
							if (mode != Engine::kAuto && blocked.empty()) {
								SameLine();
								TextDisabled("[%s]", Engine::ModeName(mode));
							}
							if (auto n = store.npcs.find(g_target.key); n != store.npcs.end()) {
								if (auto sp = n->second.smpPresets.find(region.name); sp != n->second.smpPresets.end() && !sp->second.empty()) {
									SameLine();
									TextDisabled("[SMP: %s]", sp->second.c_str());
								}
							}
						} else {
							SameLine();
							SetNextItemWidth(110.0f);
							BeginDisabled(!blocked.empty());
							if (BeginCombo("##engine", blocked.empty() ? Engine::ModeName(mode) : "by SPS")) {
								for (int m = 0; m < Engine::kModeCount; ++m) {
									if (Selectable(Engine::ModeName(m), m == mode)) {
										Engine::Set(g_target.key, region.name, m);
										if (m == Engine::kSmpOnly || m == Engine::kCbpcOnly) {
											Inspect::EnginesFor(g_target.key, 0.0f);  // label refresh
										}
									}
									if (IsItemHovered()) {
										SetTooltip("%s", Engine::ModeHelp(m));
									}
								}
								EndCombo();
							}
							EndDisabled();
							if (IsItemHovered()) {
								SetTooltip("%s", blocked.empty() ? "Engine for this region on this character (Auto = as your body / xml set it up)." : blocked.c_str());
							}
							if (mode == Engine::kSmpOnly && engines && eng == "CBPC") {
								SameLine();
								TextColored(kYellow, "no SMP bones here");
							}
							// 1.5: separate SMP preset (only useful where SMP moves the region)
							std::string smpCur;
							if (auto n = store.npcs.find(g_target.key); n != store.npcs.end()) {
								if (auto sp = n->second.smpPresets.find(region.name); sp != n->second.smpPresets.end()) {
									smpCur = sp->second;
								}
							}
							if (eng.find("SMP") != std::string::npos || !smpCur.empty()) {
								SameLine();
								SetNextItemWidth(170.0f);
								if (BeginCombo("##smppreset", smpCur.empty() ? "SMP: same" : ("SMP: " + smpCur).c_str())) {
									if (Selectable("same as the preset", smpCur.empty())) {
										store.AssignSmp(g_target.key, g_target.name, region.name, "");
										Apply::NotifyEdited();
									}
									for (auto& name : lib.Names(region.name)) {
										if (Selectable(name.c_str(), name == smpCur)) {
											store.AssignSmp(g_target.key, g_target.name, region.name, name);
											Apply::NotifyEdited();
										}
									}
									EndCombo();
								}
								if (IsItemHovered()) {
									SetTooltip("Use the [SMP] part of another preset for this region (the [CBPC] part still comes from the preset on the left). 'same' = one preset for both.");
								}
							}
						}  // advanced view
					}
					it = store.npcs.find(g_target.key);
					if (it != store.npcs.end() && it->second.regions.count(region.name)) {
						current = it->second.regions.at(region.name);
						NBCPP::Tweak tweak;
						if (auto tw = it->second.tweaks.find(region.name); tw != it->second.tweaks.end()) {
							tweak = tw->second;
						}
						SameLine();
						const auto label = std::format("Sliders for this NPC{}###tweak", tweak.IsNeutral() ? "" : " (changed)");
						if (!adv) {
							if (!tweak.IsNeutral()) {
								TextDisabled("[sliders changed]");
							} else {
								NewLine();
							}
						} else if (TreeNode(label.c_str())) {
							bool ch = false;
							TextDisabled("Only for %s, on top of %s. The preset itself is not changed.", g_target.name.c_str(), current.c_str());
							SeparatorText(CbpcLabel(region.name).c_str());
							ch |= SimpleSliders(tweak.simple, true);
							SeparatorText(SmpLabel(region.name).c_str());
							ch |= SmpSliders(tweak.smp);
							if (ch) {
								store.SetTweak(g_target.key, region.name, tweak);
								Apply::NotifyEdited();
							}
							TreePop();
						}
					}
					PopID();
				}
				UI::AdvancedHint("engine per region, separate SMP preset, sliders per NPC");
				if (store.npcs.count(g_target.key)) {
					if (Button("Clear all regions for this NPC")) {
						store.Unmanage(g_target.key);
						Apply::NotifyEdited();
					}
				}
			}

			SeparatorText("NPCs with presets");
			if (store.npcs.empty()) {
				TextDisabled("No NPCs assigned yet.");
			} else if (BeginTable("nbcpp_managed", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
				TableSetupColumn("NPC");
				TableSetupColumn("ID");
				TableSetupColumn("Presets");
				TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 110.0f);
				TableHeadersRow();
				std::string toRemove;
				for (auto& [key, npc] : store.npcs) {
					TableNextRow();
					TableNextColumn();
					TextS(npc.name);
					TableNextColumn();
					TextS(key);
					TableNextColumn();
					bool missing = false;
					for (auto& [region, preset] : npc.regions) {
						missing = missing || !lib.Find(region, preset);
					}
					if (missing) {
						TextColored(kYellow, "%s (missing preset)", Summary(npc.regions).c_str());
					} else {
						TextWrapped("%s", Summary(npc.regions).c_str());
					}
					TableNextColumn();
					PushID(key.c_str());
					if (SmallButton("Select")) {
						g_target = { key, npc.name, 0.0f, false };
						g_hasTarget = true;
					}
					SameLine();
					if (SmallButton("Remove")) {
						toRemove = key;
					}
					PopID();
				}
				EndTable();
				if (!toRemove.empty()) {
					store.Unmanage(toRemove);
					Apply::NotifyEdited();
				}
			}
			RenderApplyBar();
			NBCPP_TRY_END("UI NPCs")
		}

		// ------------------------------------------------------------ preset editor helpers
		std::string g_region;
		std::string g_presetName;
		NBCPP::Preset g_edit;
		bool g_editLoaded{ false };
		bool g_editDirty{ false };
		bool g_advanced{ false };
		bool g_linkXYZ{ true };
		char g_newName[64]{};
		char g_desc[256]{};
		char g_tags[128]{};
		std::string g_importStatus;

		const char* kModeNames[] = { "Exact", "+/- normal", "x normal" };
		const char* kModeTips =
			"Exact: this value, whatever your CBPC config says.\n"
			"+/- normal: your normal value plus or minus this amount.\n"
			"x normal: your normal value times this factor (x1 = unchanged).\n"
			"'Normal' = the value from your installed CBPC configs, so +/- and x presets work with any body setup.";

		void LoadEdit()
		{
			auto p = PresetLibrary::Get().Find(g_region, g_presetName);
			if (p) {
				g_edit = *p;
			} else {
				g_edit = {};
				g_edit.region = g_region;
			}
			std::snprintf(g_desc, sizeof(g_desc), "%s", g_edit.description.c_str());
			std::snprintf(g_tags, sizeof(g_tags), "%s", g_edit.tags.c_str());
			g_editLoaded = true;
			g_editDirty = false;
		}

		std::vector<std::string> RegionAliases()
		{
			return CbpcData::Get().AliasesForRegion(g_region);
		}

		// aliases a part key (selector or alias) stands for
		std::vector<std::string> AliasesOf(const std::string& a_key)
		{
			if (!Resolve::IsSelector(a_key)) {
				return { a_key };
			}
			std::vector<std::string> out;
			for (auto& a : RegionAliases()) {
				if (Resolve::MatchSelector(a_key, a)) {
					out.push_back(a);
				}
			}
			return out;
		}

		std::optional<NBCPP::Value> BaseFor(const std::string& a_key, const std::string& a_param)
		{
			for (auto& a : AliasesOf(a_key)) {
				if (auto b = CbpcData::Get().BaseValue(a, a_param)) {
					return b;
				}
			}
			if (auto d = Resolve::KnownDefault(a_param)) {
				return NBCPP::Value{ *d, *d };
			}
			return std::nullopt;
		}

		std::string PartLabel(const std::string& a_key)
		{
			if (a_key == "*") return "All parts (*)";
			if (a_key == "*L") return "All left parts (*L)";
			if (a_key == "*R") return "All right parts (*R)";
			if (a_key == "*0") return "Parts without a number (*0)";
			if (Resolve::IsSelector(a_key)) {
				return std::format("Chain bone {} ({})", a_key.substr(1), a_key);
			}
			return a_key;
		}

		// Params with exactly one upper case X/Y/Z: their siblings on the other axes.
		std::vector<std::string> AxisSiblings(const std::string& a_param)
		{
			int count = 0;
			std::size_t pos = 0;
			for (std::size_t i = 0; i < a_param.size(); ++i) {
				if (a_param[i] == 'X' || a_param[i] == 'Y' || a_param[i] == 'Z') {
					++count;
					pos = i;
				}
			}
			std::vector<std::string> out;
			if (count != 1) {
				return out;
			}
			for (char c : { 'X', 'Y', 'Z' }) {
				if (c != a_param[pos]) {
					auto s = a_param;
					s[pos] = c;
					out.push_back(s);
				}
			}
			return out;
		}

		void ConvertMode(NBCPP::Num& a_num, NBCPP::Mode a_new, std::optional<float> a_base)
		{
			if (a_num.mode == a_new) {
				return;
			}
			float result{};
			const bool have = Resolve::Apply(a_num, a_base, result);
			switch (a_new) {
			case NBCPP::Mode::Absolute:
				a_num.v = have ? result : (a_base ? *a_base : 0.0f);
				break;
			case NBCPP::Mode::Relative:
				a_num.v = (have && a_base) ? result - *a_base : 0.0f;
				break;
			case NBCPP::Mode::Factor:
				a_num.v = (have && a_base && std::fabs(*a_base) > 1e-6f) ? result / *a_base : 1.0f;
				break;
			}
			a_num.mode = a_new;
		}

		bool NumSlider(const char* a_id, NBCPP::Num& a_num, std::optional<float> a_base, const std::string& a_param)
		{
			float lo = 0.0f, hi = 1.0f;
			const char* fmt = "%.4g";
			const float b = a_base ? std::fabs(*a_base) : 0.0f;
			switch (a_num.mode) {
			case NBCPP::Mode::Factor:
				lo = 0.0f;
				hi = std::max(3.0f, a_num.v * 1.5f);
				fmt = "x%.3g";
				break;
			case NBCPP::Mode::Relative:
				hi = std::max({ b * 2.0f, std::fabs(a_num.v) * 1.5f, 0.5f });
				lo = -hi;
				fmt = "%+.4g";
				break;
			case NBCPP::Mode::Absolute:
				{
					float m = std::max(b, std::fabs(a_num.v));
					if (Util::IContains(a_param, "amplitude")) {
						lo = 0.0f;
						hi = std::max(3.0f, m * 1.5f);
					} else {
						hi = m > 0.0f ? m * 3.0f : 1.0f;
						const bool signedParam = Util::IContains(a_param, "offset") || Util::IContains(a_param, "rotational") ||
						                         Util::IContains(a_param, "spread") || Util::IContains(a_param, "gravity") || a_num.v < 0.0f ||
						                         (a_base && *a_base < 0.0f);
						lo = signedParam ? -hi : 0.0f;
					}
				}
				break;
			}
			SetNextItemWidth(-1.0f);
			bool changed = SliderFloat(a_id, &a_num.v, lo, hi, fmt);
			Tip("Drag, or Ctrl+click to type any value.");
			if (!std::isfinite(a_num.v)) {
				a_num.v = 0.0f;
			}
			return changed;
		}

		// One part (selector or alias) of the advanced editor.
		void RenderPart(const std::string& a_key)
		{
			auto it = g_edit.cbpc.find(a_key);
			const std::size_t count = it == g_edit.cbpc.end() ? 0 : it->second.size();
			auto header = std::format("{}  ({} value(s))###part_{}", PartLabel(a_key), count, a_key);
			if (!CollapsingHeader(header.c_str(), count ? ImGuiTreeNodeFlags_DefaultOpen : 0)) {
				return;
			}
			PushID(a_key.c_str());
			auto aliases = AliasesOf(a_key);
			if (Resolve::IsSelector(a_key)) {
				std::string list;
				for (auto& a : aliases) {
					list += (list.empty() ? "" : ", ") + a;
				}
				TextDisabled("Affects: %s", list.empty() ? "nothing in your CBPC setup" : list.c_str());
			} else {
				std::string nodes;
				for (auto& n : CbpcData::Get().NodesForAlias(a_key)) {
					nodes += (nodes.empty() ? "" : ", ") + n;
				}
				TextDisabled("Skeleton node(s): %s", nodes.empty() ? "none (not in your CBPC master configs)" : nodes.c_str());
			}
			if (SmallButton("Physics off (amplitude x0)")) {
				g_edit.cbpc[a_key]["amplitude"] = { { NBCPP::Mode::Factor, 0.0f }, { NBCPP::Mode::Factor, 0.0f } };
				g_editDirty = true;
			}
			SameLine();
			if (SmallButton("Remove this part")) {
				g_edit.cbpc.erase(a_key);
				g_editDirty = true;
				PopID();
				return;
			}

			it = g_edit.cbpc.find(a_key);
			if (it != g_edit.cbpc.end() && !it->second.empty() &&
				BeginTable("params", 6, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
				TableSetupColumn("Parameter", ImGuiTableColumnFlags_WidthFixed, 160.0f);
				TableSetupColumn("How", ImGuiTableColumnFlags_WidthFixed, 105.0f);
				TableSetupColumn("Value (weight 100)");
				TableSetupColumn("Weight 0", ImGuiTableColumnFlags_WidthFixed, 120.0f);
				TableSetupColumn("Normal -> result", ImGuiTableColumnFlags_WidthFixed, 150.0f);
				TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 24.0f);
				TableHeadersRow();
				std::string toRemove;
				std::vector<std::pair<std::string, NBCPP::Entry>> propagate;
				for (auto& [param, e] : it->second) {
					PushID(param.c_str());
					const auto base = BaseFor(a_key, param);
					const std::optional<float> b100 = base ? std::optional<float>(base->w100) : std::nullopt;
					const std::optional<float> b0 = base ? std::optional<float>(base->w0) : std::nullopt;
					const bool linked = e.w0.mode == e.w100.mode && e.w0.v == e.w100.v;
					bool changed = false;

					TableNextRow();
					TableNextColumn();
					TextS(param);
					Tip(ParamHelp(param));
					TableNextColumn();
					SetNextItemWidth(-1.0f);
					int mode = static_cast<int>(e.w100.mode);
					if (BeginCombo("##mode", kModeNames[mode])) {
						for (int m = 0; m < 3; ++m) {
							if (Selectable(kModeNames[m], m == mode)) {
								ConvertMode(e.w100, static_cast<NBCPP::Mode>(m), b100);
								ConvertMode(e.w0, static_cast<NBCPP::Mode>(m), b0);
								changed = true;
							}
						}
						EndCombo();
					}
					Tip(kModeTips);
					TableNextColumn();
					if (NumSlider("##v", e.w100, b100, param)) {
						if (linked) {
							e.w0 = e.w100;
						}
						changed = true;
					}
					TableNextColumn();
					SetNextItemWidth(-1.0f);
					if (InputFloat("##w0", &e.w0.v, 0.0f, 0.0f, "%.4g")) {
						e.w0.mode = e.w100.mode;
						changed = true;
					}
					Tip(linked ? "Same as weight 100. Type a different value to make thin NPCs (weight 0) move differently." :
					             "Value for NPC weight 0 (CBPC blends between weight 0 and 100).");
					TableNextColumn();
					float r = 0.0f;
					if (Resolve::Apply(e.w100, b100, r)) {
						TextDisabled("%s -> %s", b100 ? Util::FormatFloat(*b100).c_str() : "?", Util::FormatFloat(r).c_str());
					} else {
						TextColored(kYellow, "no normal value");
						Tip("Your CBPC configs do not set this parameter, so +/- and x have nothing to work on. Use Exact.");
					}
					TableNextColumn();
					if (SmallButton("x")) {
						toRemove = param;
					}
					Tip("Remove (back to normal)");
					if (changed) {
						g_editDirty = true;
						if (g_linkXYZ) {
							propagate.push_back({ param, e });
						}
					}
					PopID();
				}
				EndTable();
				for (auto& [param, e] : propagate) {
					for (auto& sib : AxisSiblings(param)) {
						if (it->second.count(sib)) {
							it->second[sib] = e;
						}
					}
				}
				if (!toRemove.empty()) {
					it->second.erase(toRemove);
					if (it->second.empty()) {
						g_edit.cbpc.erase(it);
					}
					g_editDirty = true;
				}
			}

			// add parameter
			std::vector<std::string> params = Config().paramList;
			std::set<std::string> seen(params.begin(), params.end());
			for (auto& a : aliases) {
				for (auto& p : CbpcData::Get().BaseParams(a)) {
					if (seen.insert(p).second) {
						params.push_back(p);
					}
				}
			}
			SetNextItemWidth(260.0f);
			if (BeginCombo("Add parameter", "choose...")) {
				auto cur = g_edit.cbpc.find(a_key);
				for (auto& param : params) {
					if (cur != g_edit.cbpc.end() && cur->second.count(param)) {
						continue;
					}
					if (Selectable(param.c_str())) {
						auto add = [&](const std::string& p) {
							NBCPP::Entry e{ { NBCPP::Mode::Factor, 1.0f }, { NBCPP::Mode::Factor, 1.0f } };
							if (!BaseFor(a_key, p)) {
								e = { { NBCPP::Mode::Absolute, 0.0f }, { NBCPP::Mode::Absolute, 0.0f } };
							}
							g_edit.cbpc[a_key].emplace(p, e);
						};
						add(param);
						if (g_linkXYZ) {
							for (auto& sib : AxisSiblings(param)) {
								if (std::find(params.begin(), params.end(), sib) != params.end()) {
									add(sib);
								}
							}
						}
						g_editDirty = true;
						break;
					}
					Tip(ParamHelp(param));
				}
				EndCombo();
			}
			PopID();
		}

		bool FactorSlider(const char* a_label, float& a_v, float a_lo, float a_hi, const std::string& a_tip)
		{
			bool changed = false;
			PushID(a_label);
			SetNextItemWidth(260.0f);
			if (SliderFloat(a_label, &a_v, a_lo, a_hi, "x%.2f")) {
				changed = true;
			}
			Tip(a_tip + "\n1.00 = unchanged. Ctrl+click to type.");
			SameLine();
			if (SmallButton("1")) {
				a_v = 1.0f;
				changed = true;
			}
			Tip("Reset to 1.00");
			if (!std::isfinite(a_v)) {
				a_v = 1.0f;
			}
			a_v = std::clamp(a_v, 0.0f, 20.0f);
			PopID();
			return changed;
		}

		bool AddSlider(const char* a_label, float& a_v, float a_lo, float a_hi, const std::string& a_tip)
		{
			bool changed = false;
			PushID(a_label);
			SetNextItemWidth(260.0f);
			if (SliderFloat(a_label, &a_v, a_lo, a_hi, "%+.3f")) {
				changed = true;
			}
			Tip(a_tip + "\n0 = unchanged. Ctrl+click to type.");
			SameLine();
			if (SmallButton("0")) {
				a_v = 0.0f;
				changed = true;
			}
			Tip("Reset to 0");
			if (!std::isfinite(a_v)) {
				a_v = 0.0f;
			}
			a_v = std::clamp(a_v, -100.0f, 100.0f);
			PopID();
			return changed;
		}

		std::string CbpcLabel(const std::string& a_region)
		{
			auto r = Config().FindRegion(a_region);
			if (r && !r->cbpcLabel.empty()) {
				return r->cbpcLabel;
			}
			return Util::IContains(a_region, "genital") ? "Hard / erect (CBPC)" : "CBPC (bounce)";
		}

		std::string SmpLabel(const std::string& a_region)
		{
			auto r = Config().FindRegion(a_region);
			if (r && !r->smpLabel.empty()) {
				return r->smpLabel;
			}
			return Util::IContains(a_region, "genital") ? "Soft (SMP)" : "SMP (Faster HDT-SMP)";
		}

		// a_forNpc: sliders of one NPC on top of its preset
		bool SimpleSliders(SimpleParams& s, bool a_forNpc)
		{
			bool ch = false;
			if (RadioButton(a_forNpc ? "On the preset" : "On the values of this preset", !s.onNormal)) {
				s.onNormal = false;
				ch = true;
			}
			SameLine();
			if (RadioButton("On your normal values", s.onNormal)) {
				s.onNormal = true;
				ch = true;
			}
			HelpMarker(a_forNpc ?
			               "On the preset: x1.2 = 20% more than the preset gives (e.g. 20% more than Firm_Big).\nOn your normal values: x1.2 = 20% more than your installed CBPC values, the preset's own value for that slider is ignored." :
			               "On the values of this preset: the sliders scale what the advanced values give.\nOn your normal values: the sliders scale your installed CBPC values and replace the advanced value for the same parameter.");
			ch |= FactorSlider("Bounce (overall)", s.bounce, 0.0f, 3.0f, "amplitude: how strongly everything reacts to movement.");
			ch |= FactorSlider("Up / down", s.upDown, 0.0f, 3.0f, "linearZ: vertical jiggle.");
			ch |= FactorSlider("Side to side", s.sideToSide, 0.0f, 3.0f, "linearX: sideways jiggle (and how far breasts spread apart).");
			ch |= FactorSlider("Front / back", s.frontBack, 0.0f, 3.0f, "linearY: forward / backward jiggle.");
			ch |= FactorSlider("Rotation", s.rotation, 0.0f, 3.0f, "rotational X/Y/Z: tilting / swinging.");
			ch |= FactorSlider("Stiffness (firm)", s.stiffness, 0.1f, 4.0f, "stiffness: higher = firmer, faster spring back.");
			ch |= FactorSlider("Damping (settle)", s.damping, 0.1f, 4.0f, "damping: higher = stops wobbling sooner. Lower = keeps bouncing.");
			ch |= FactorSlider("Range (how far)", s.range, 0.0f, 3.0f, "max/min offsets: how far the part may move from rest.");
			ch |= FactorSlider("Spread", s.spread, 0.0f, 3.0f, "spread forces: movement on one axis pushing another (e.g. breasts moving apart when bouncing).");
			ch |= FactorSlider("Tip movement", s.tipMovement, 0.0f, 3.0f, "Movement of chain bones 2 and higher (nipple / tip area) only.");
			SeparatorText("Gravity");
			ch |= AddSlider("Sag (pull down)", s.sag, -0.5f, 1.0f, "Added to CBPC gravityBias: a constant pull downwards. Higher = hangs lower and swings around a lower point.\nMost configs use 0, so this is an amount, not a factor.");
			ch |= AddSlider("Lift (rest height)", s.lift, -5.0f, 5.0f, "Added to CBPC gravityCorrection: moves the rest position up (+) or down (-), in game units.");
			SeparatorText("Clothing");
			TextDisabled("CBPC lowers or raises bounce automatically depending on what the NPC wears.");
			ch |= FactorSlider("Clothed", s.clothed, 0.0f, 3.0f, "breastClothedAmplitude: bounce when wearing clothes.");
			ch |= FactorSlider("Light armor", s.lightArmor, 0.0f, 3.0f, "breastLightArmoredAmplitude: bounce in light armor.");
			ch |= FactorSlider("Heavy armor", s.heavyArmor, 0.0f, 3.0f, "breastHeavyArmoredAmplitude: bounce in heavy armor.");
			if (Button("Reset sliders")) {
				const bool mode = s.onNormal;
				s = {};
				s.onNormal = mode;
				ch = true;
			}
			return ch;
		}

		bool SmpSliders(SmpParams& s)
		{
			bool ch = false;
			ch |= FactorSlider("Weight##smp", s.weight, 0.0f, 3.0f, "Bone mass. Higher = heavier, swings more and slower.");
			ch |= FactorSlider("Gravity##smp", s.gravity, 0.0f, 3.0f, "How much gravity pulls (sag).");
			ch |= FactorSlider("Damping##smp", s.damping, 0.25f, 4.0f, "Higher = settles faster / less wobble.");
			ch |= FactorSlider("Stiffness##smp", s.stiffness, 0.1f, 4.0f, "Spring strength back to rest. Higher = firmer.");
			ch |= FactorSlider("Range##smp", s.range, 0.0f, 3.0f, "How far it may move (joint limits). Lower = less swing / spread.");
			if (Checkbox("Frozen (no SMP movement)", &s.frozen)) {
				ch = true;
			}
			if (SmallButton("Reset SMP sliders")) {
				s = {};
				ch = true;
			}
			return ch;
		}

		void RenderSimple()
		{
			TextDisabled("A few sliders that scale values. They work together with the advanced values.");
			if (SimpleSliders(g_edit.simple, false)) {
				g_editDirty = true;
			}
		}

		void RenderAdvanced()
		{
			Checkbox("Link X / Y / Z", &g_linkXYZ);
			Tip("When on, changing linearX also changes linearY and linearZ (if they are in the same part), and adding one adds all three.");
			SameLine();
			if (Button("Copy right -> left")) {
				int n = Resolve::Mirror(g_edit.cbpc, 'R');
				g_status = std::format("Mirrored {} value(s) from right to left (side movement mirrored).", n);
				g_editDirty = g_editDirty || n > 0;
			}
			Tip("Copies every right side value (*R, RBreast, ExtraBreast1R ...) to the left side. Side-to-side limits and rotations are mirrored.");
			SameLine();
			if (Button("Copy left -> right")) {
				int n = Resolve::Mirror(g_edit.cbpc, 'L');
				g_status = std::format("Mirrored {} value(s) from left to right.", n);
				g_editDirty = g_editDirty || n > 0;
			}

			std::vector<std::string> parts;
			for (auto& [k, _] : g_edit.cbpc) {
				parts.push_back(k);
			}
			std::sort(parts.begin(), parts.end(), [](const std::string& a, const std::string& b) {
				int sa = Resolve::Specificity(a), sb = Resolve::Specificity(b);
				return sa != sb ? sa < sb : a < b;
			});
			if (parts.empty()) {
				TextDisabled("No advanced values yet. Add a part below (start with 'All parts').");
			}
			for (auto& k : parts) {
				RenderPart(k);
			}

			std::vector<std::string> options{ "*", "*L", "*R", "*0", "*1", "*2", "*3", "*1L", "*1R", "*2L", "*2R", "*3L", "*3R" };
			for (auto& a : RegionAliases()) {
				options.push_back(a);
			}
			SetNextItemWidth(260.0f);
			if (BeginCombo("Add part", "choose...")) {
				for (auto& o : options) {
					if (g_edit.cbpc.count(o)) {
						continue;
					}
					if (Selectable(PartLabel(o).c_str())) {
						g_edit.cbpc[o];  // empty part, parameters added below it
						g_editDirty = true;
					}
				}
				EndCombo();
			}
			HelpMarker("A part is either a group (*, *L, *1 ...) or one exact CBPC alias. When several match, the most exact wins: alias > chain+side > chain > side > all.");
		}

		// ---- SMP per bone ----
		std::string BoneShort(const std::string& a_bone)
		{
			// "NPC Genitals01 [Gen01]" -> "Gen01"
			auto lb = a_bone.rfind('[');
			auto rb = a_bone.rfind(']');
			if (lb != std::string::npos && rb != std::string::npos && rb > lb + 1) {
				return a_bone.substr(lb + 1, rb - lb - 1);
			}
			return a_bone;
		}

		std::vector<std::string> BonesOfSelector(const std::string& a_sel)
		{
			std::vector<std::string> out;
			for (auto& b : SMP::RegionBones(g_region)) {
				if (a_sel == "*" || Util::IEquals(a_sel, b) || Util::IContains(b, a_sel)) {
					out.push_back(b);
				}
			}
			return out;
		}

		std::optional<float> SmpBase(const std::string& a_sel, const std::string& a_param)
		{
			for (auto& b : BonesOfSelector(a_sel)) {
				if (auto info = SMP::FindBone(b)) {
					for (auto key : { a_param, a_param + "X" }) {
						if (auto it = info->values.find(key); it != info->values.end()) {
							return it->second;
						}
					}
				}
			}
			return std::nullopt;
		}

		bool IsAngle(const std::string& p)
		{
			return Util::IStartsWith(p, "jointAngularLower") || Util::IStartsWith(p, "jointAngularUpper") || Util::IStartsWith(p, "jointAngularRest");
		}

		bool SmpNumSlider(const char* a_id, NBCPP::Num& a_num, std::optional<float> a_base, const std::string& a_param)
		{
			float lo = 0.0f, hi = 1.0f;
			const char* fmt = "%.4g";
			const float b = a_base ? std::fabs(*a_base) : 0.0f;
			switch (a_num.mode) {
			case NBCPP::Mode::Factor:
				hi = std::max(3.0f, a_num.v * 1.5f);
				fmt = "x%.3g";
				break;
			case NBCPP::Mode::Relative:
				hi = IsAngle(a_param) ? 1.0f : std::max({ b * 2.0f, std::fabs(a_num.v) * 1.5f, 0.5f });
				lo = -hi;
				fmt = "%+.4g";
				break;
			case NBCPP::Mode::Absolute:
				if (IsAngle(a_param)) {
					lo = -3.1416f;
					hi = 3.1416f;
				} else if (a_param == "linearDamping" || a_param == "angularDamping" || a_param == "friction" || a_param == "rollingFriction" || a_param == "restitution") {
					hi = 1.0f;
				} else if (a_param == "gravity") {
					lo = -1.0f;
					hi = 3.0f;
				} else {
					hi = std::max({ b * 3.0f, std::fabs(a_num.v) * 1.5f, 1.0f });
					lo = (Util::IContains(a_param, "Lower") || Util::IContains(a_param, "Rest") || a_num.v < 0.0f) ? -hi : 0.0f;
				}
				break;
			}
			SetNextItemWidth(-1.0f);
			bool changed = SliderFloat(a_id, &a_num.v, lo, hi, fmt);
			Tip("Drag, or Ctrl+click to type any value.");
			if (!std::isfinite(a_num.v)) {
				a_num.v = 0.0f;
			}
			return changed;
		}

		void RenderSmpBones()
		{
			auto bones = SMP::RegionBones(g_region);
			if (bones.empty()) {
				TextDisabled("No SMP xml in SKSE\\Plugins\\hdtSkinnedMeshConfigs has moving bones of this region.");
			}
			std::vector<std::string> parts;
			for (auto& [k, _] : g_edit.smpBones) {
				parts.push_back(k);
			}
			std::string removePart;
			for (auto& part : parts) {
				auto& params = g_edit.smpBones[part];
				auto matched = BonesOfSelector(part);
				auto header = std::format("{}  ({} bone(s), {} value(s))###smpbone_{}", part == "*" ? std::string("All bones of the region (*)") : part, matched.size(), params.size(), part);
				if (!CollapsingHeader(header.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
					continue;
				}
				PushID(part.c_str());
				std::string list;
				for (auto& b : matched) {
					list += (list.empty() ? "" : ", ") + b;
				}
				TextDisabled("Bones: %s", list.empty() ? "none of your SMP files" : list.c_str());
				SameLine();
				if (SmallButton("Remove")) {
					removePart = part;
				}
				if (!params.empty() && BeginTable("smpparams", 5, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
					TableSetupColumn("Parameter", ImGuiTableColumnFlags_WidthFixed, 170.0f);
					TableSetupColumn("How", ImGuiTableColumnFlags_WidthFixed, 105.0f);
					TableSetupColumn("Value");
					TableSetupColumn("File -> result", ImGuiTableColumnFlags_WidthFixed, 170.0f);
					TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 24.0f);
					TableHeadersRow();
					std::string toRemove;
					for (auto& [param, e] : params) {
						PushID(param.c_str());
						const auto base = SmpBase(part, param);
						TableNextRow();
						TableNextColumn();
						TextS(param);
						Tip(ParamHelp(param));
						TableNextColumn();
						SetNextItemWidth(-1.0f);
						int mode = static_cast<int>(e.w100.mode);
						if (BeginCombo("##mode", kModeNames[mode])) {
							for (int m = 0; m < 3; ++m) {
								if (Selectable(kModeNames[m], m == mode)) {
									ConvertMode(e.w100, static_cast<NBCPP::Mode>(m), base);
									e.w0 = e.w100;
									g_editDirty = true;
								}
							}
							EndCombo();
						}
						Tip("Exact: this value. +/- and x: on the value in the SMP xml file the NPC uses (\"normal\" = your installed file).");
						TableNextColumn();
						if (SmpNumSlider("##v", e.w100, base, param)) {
							e.w0 = e.w100;
							g_editDirty = true;
						}
						TableNextColumn();
						float r = 0.0f;
						if (Resolve::Apply(e.w100, base, r)) {
							if (IsAngle(param)) {
								TextDisabled("%s -> %s (%.0f deg)", base ? Util::FormatFloat(*base).c_str() : "?", Util::FormatFloat(r).c_str(), r * 57.2958f);
							} else {
								TextDisabled("%s -> %s", base ? Util::FormatFloat(*base).c_str() : "?", Util::FormatFloat(r).c_str());
							}
						} else {
							TextColored(kYellow, "not in file");
							Tip("The xml has no value for this, so +/- and x do nothing. Use Exact.");
						}
						TableNextColumn();
						if (SmallButton("x")) {
							toRemove = param;
						}
						PopID();
					}
					EndTable();
					if (!toRemove.empty()) {
						params.erase(toRemove);
						g_editDirty = true;
					}
				}
				SetNextItemWidth(260.0f);
				if (BeginCombo("Add parameter##smp", "choose...")) {
					std::vector<std::string> all;
					for (auto& p : SmpXml::BoneParams()) {
						all.push_back(p);
						if (Util::IStartsWith(p, "joint") || p == "inertia") {
							for (const char* ax : { "X", "Y", "Z" }) {
								all.push_back(p + ax);
							}
						}
					}
					for (auto& p : all) {
						if (params.count(p)) {
							continue;
						}
						if (Selectable(p.c_str())) {
							params[p] = { { NBCPP::Mode::Factor, 1.0f }, { NBCPP::Mode::Factor, 1.0f } };
							if (!SmpBase(part, p)) {
								params[p] = { { NBCPP::Mode::Absolute, 0.0f }, { NBCPP::Mode::Absolute, 0.0f } };
							}
							g_editDirty = true;
						}
						Tip(ParamHelp(p));
					}
					EndCombo();
				}
				PopID();
			}
			if (!removePart.empty()) {
				g_edit.smpBones.erase(removePart);
				g_editDirty = true;
			}
			SetNextItemWidth(260.0f);
			if (BeginCombo("Add bone", "choose...")) {
				std::vector<std::string> options{ "*" };
				for (auto& b : bones) {
					options.push_back(BoneShort(b));
				}
				for (auto& o : options) {
					if (g_edit.smpBones.count(o)) {
						continue;
					}
					if (Selectable(o == "*" ? "All bones of the region (*)" : o.c_str())) {
						g_edit.smpBones[o];
						g_editDirty = true;
					}
				}
				EndCombo();
			}
			HelpMarker("A bone entry matches every SMP bone whose name contains it (Gen01 = NPC Genitals01 [Gen01]). The longest match wins, * is for all bones.\n"
					   "Joint values belong to the joint that connects the bone to its parent: limits and rest angle are in radians (1 = 57 degrees).");
		}

		void RenderSmp()
		{
			if (!SMP::Available()) {
				TextColored(kYellow, "Faster HDT-SMP not found (or SMP disabled in settings): these values are kept but not used in game.");
			}
			if (Env::SPSLoaded() && Util::IContains(g_region, "genital") && Config().smpSkipGenitalsWithSPS) {
				TextColored(kYellow, "Schlong Physics Swapper: genital SMP is left to SPS (setting). Use 'Export SMP xml' below for everybody, or switch the setting to follow SPS.");
			}
			SeparatorText("Multipliers (whole region)");
			if (SmpSliders(g_edit.smp)) {
				g_editDirty = true;
			}
			SeparatorText("Per bone");
			RenderSmpBones();
			SeparatorText("Export");
			if (Button("Export SMP xml")) {
				g_status = SMP::ExportRegion(g_region, g_edit.Smp(), std::format("preset {}/{}", g_region, g_presetName));
			}
			Tip("Writes tuned copies of every SMP xml with bones of this region to NBCPP\\Exports\\SMP.\nCopy them into your own mod to use this SMP tuning for everybody, without NBCPP switching files at runtime.");
			SameLine();
			if (SmallButton("Rescan SMP files")) {
				SMP::ScanFiles();
			}
		}

		void RenderCollision()
		{
			if (!Config().collisionEnabled) {
				TextColored(kYellow, "Collision presets are off in settings: kept but not used.");
			}
			auto nodes = CbpcData::Get().CollisionNodesForRegion(g_region);
			if (nodes.empty()) {
				TextDisabled("Your CBPC collision configs have no collision spheres for this region.");
			}
			auto getFactor = [&](const std::string& key) -> float {
				auto it = g_edit.collision.find(key);
				if (it == g_edit.collision.end()) {
					return 1.0f;
				}
				auto p = it->second.find("radius");
				return p == it->second.end() ? 1.0f : p->second.w100.v;
			};
			auto setFactor = [&](const std::string& key, float f) {
				if (std::fabs(f - 1.0f) < 1e-4f) {
					g_edit.collision[key].erase("radius");
					if (g_edit.collision[key].empty()) {
						g_edit.collision.erase(key);
					}
				} else {
					g_edit.collision[key]["radius"] = { { NBCPP::Mode::Factor, f }, { NBCPP::Mode::Factor, f } };
				}
				g_editDirty = true;
			};
			float all = getFactor("*");
			if (FactorSlider("All collision spheres", all, 0.0f, 3.0f, "Size of the collision spheres / capsules of this region. Bigger = other body parts and hands push it sooner. 0 = no collision.")) {
				setFactor("*", all);
			}
			if (!nodes.empty() && TreeNode("Per node")) {
				for (auto& n : nodes) {
					float f = getFactor(n);
					if (FactorSlider(n.c_str(), f, 0.0f, 3.0f, "Only this node (wins over 'All').")) {
						setFactor(n, f);
					}
				}
				TreePop();
			}
			TextDisabled("Collision is per NPC: an NPC assignment's collision replaces rule collision for that NPC.");
		}

		void ExportImport()
		{
			auto& lib = PresetLibrary::Get();
			if (Button("Export this preset")) {
				NBCPP::Preset p = g_edit;
				p.description = g_desc;
				p.tags = g_tags;
				auto path = kExportDir / (Util::SafeName(g_region) + "_" + Util::SafeName(g_presetName) + ".txt");
				std::string err;
				if (!Util::IsOursOrMissing(path, kUserMarker)) {
					g_importStatus = path.filename().string() + " exists and is not an NBCPP file.";
				} else if (Util::WriteTextAtomic(path, WritePreset(p, kUserMarker), err)) {
					g_importStatus = "Exported to Data\\SKSE\\Plugins\\NBCPP\\Exports\\" + path.filename().string() + " (MO2: Overwrite). Share this file; others put it in Exports and press Import.";
					Backup::ArchiveExport(path, "Presets");
				} else {
					g_importStatus = err;
				}
			}
			Tip("Writes one preset file you can share. Presets with +/- and x values work on any body / CBPC setup.");
			SameLine();
			if (Button("Import all from Exports")) {
				int added = 0, skipped = 0;
				std::error_code ec;
				for (std::filesystem::directory_iterator it(kExportDir, ec), end; !ec && it != end; it.increment(ec)) {
					auto name = it->path().filename().string();
					if (!Util::IEquals(it->path().extension().string(), ".txt") || Util::IStartsWith(name, "Inspect_")) {
						continue;
					}
					std::string text;
					NBCPP::Preset p;
					std::vector<std::string> errors;
					if (!Util::ReadText(it->path(), text) || !ParsePreset(text, name, "", p, errors) || p.region.empty() || p.name.empty()) {
						++skipped;
						continue;
					}
					if (!Config().FindRegion(p.region)) {
						++skipped;
						continue;
					}
					p.region = Config().FindRegion(p.region)->name;
					// never replace an existing preset: add "_imported" (and a number when needed)
					std::string name0 = p.name;
					for (int n = 1; lib.Find(p.region, p.name) && n < 100; ++n) {
						p.name = Util::SafeName(name0 + (n == 1 ? std::string("_imported") : std::format("_imported{}", n)));
					}
					if (lib.Find(p.region, p.name)) {
						++skipped;
						continue;
					}
					p.builtin = false;
					std::string msg;
					if (lib.SaveUser(p, msg)) {
						Backup::Request(Backup::Trigger::Settings, "presets");
						++added;
					} else {
						++skipped;
					}
				}
				g_importStatus = std::format("Imported {} preset(s), {} skipped (unreadable, unknown region or not a preset).", added, skipped);
			}
			Tip("Reads every preset file in Data\\SKSE\\Plugins\\NBCPP\\Exports. Existing presets are never replaced.");
			if (!g_importStatus.empty()) {
				TextWrapped("%s", g_importStatus.c_str());
			}
		}

		// ------------------------------------------------------------ preset tab
		void __stdcall RenderPresets()
		{
			NBCPP_TRY_BEGIN
			if (!UI::AdvancedPage("Edit CBPC Presets: make and edit your own physics presets (bounce, collision, SMP) per body region. Not needed if the shipped presets are fine for you.")) {
				return;
			}
			auto& store = Store::Get();
			std::lock_guard g(store.lock);
			EnsureLoaded();
			auto& lib = PresetLibrary::Get();
			if (g_region.empty() && !Config().regions.empty()) {
				g_region = Config().regions.front().name;
			}

			SeparatorText("Region and preset");
			SetNextItemWidth(200.0f);
			if (BeginCombo("Region", g_region.c_str())) {
				for (auto& r : Config().regions) {
					if (Selectable(r.name.c_str(), r.name == g_region)) {
						g_region = r.name;
						g_presetName.clear();
						g_editLoaded = false;
					}
				}
				EndCombo();
			}
			SameLine();
			SetNextItemWidth(280.0f);
			if (BeginCombo("Preset", g_presetName.empty() ? "(choose)" : g_presetName.c_str())) {
				for (auto& name : lib.Names(g_region)) {
					auto p = lib.Find(g_region, name);
					auto label = name + (p && p->builtin ? (p->user ? "  (shipped, changed)" : "  (shipped)") : "  (yours)");
					if (Selectable(label.c_str(), name == g_presetName)) {
						g_presetName = name;
						g_editLoaded = false;
					}
					if (p && !p->description.empty()) {
						Tip(p->description);
					}
				}
				EndCombo();
			}

			SetNextItemWidth(200.0f);
			InputTextWithHint("##newname", "new preset name", g_newName, sizeof(g_newName));
			SameLine();
			auto makeNew = [&](bool copy) {
				auto name = Util::SafeName(g_newName);
				if (name.empty()) {
					g_status = "Type a name first (letters, digits, _ or -).";
					return;
				}
				for (auto& existing : lib.Names(g_region)) {
					if (Util::IEquals(existing, name)) {
						g_status = "That name already exists in this region.";
						return;
					}
				}
				NBCPP::Preset p;
				if (copy && g_editLoaded) {
					p = g_edit;
					p.description = g_desc;
					p.tags = g_tags;
				}
				p.name = name;
				p.region = g_region;
				p.builtin = false;
				p.user = true;
				std::string msg;
				if (lib.SaveUser(p, msg)) {
					Backup::Request(Backup::Trigger::Settings, "presets");
					g_presetName = name;
					g_editLoaded = false;
					g_newName[0] = '\0';
					g_status = "Created preset " + name + ".";
				} else {
					g_status = msg;
				}
			};
			if (Button("New (empty)")) {
				makeNew(false);
			}
			SameLine();
			if (Button("Copy of current")) {
				makeNew(true);
			}

			if (g_presetName.empty() || !lib.Find(g_region, g_presetName)) {
				TextDisabled("Choose or create a preset.");
				SeparatorText("Share");
				ExportImport();
				RenderApplyBar();
				return;
			}
			if (!g_editLoaded) {
				LoadEdit();
			}
			const auto* stored = lib.Find(g_region, g_presetName);

			SeparatorText(("Editing: " + g_region + " / " + g_presetName).c_str());
			if (g_editDirty) {
				TextColored(kYellow, "Unsaved preset changes.");
			}
			if (Button("Save preset")) {
				g_edit.description = g_desc;
				g_edit.tags = g_tags;
				std::string msg;
				if (lib.SaveUser(g_edit, msg)) {
					Backup::Request(Backup::Trigger::Settings, "presets");
					g_editDirty = false;
					g_status = "Preset saved to UserPresets (survives mod updates).";
					Apply::NotifyEdited();
					if (!Config().autoApply) {
						g_status += " Press Apply to use it in game.";
					}
				} else {
					g_status = msg;
				}
			}
			SameLine();
			if (Button("Revert changes")) {
				g_editLoaded = false;
			}
			if (stored && stored->builtin && stored->user) {
				SameLine();
				if (Button("Back to shipped version")) {
					std::string msg;
					lib.DeleteUser(g_region, g_presetName, msg);
					g_status = msg;
					g_editLoaded = false;
					Apply::NotifyEdited();
				}
			}
			if (stored && !stored->builtin) {
				SameLine();
				if (Button("Delete preset")) {
					std::string msg;
					if (lib.DeleteUser(g_region, g_presetName, msg)) {
						g_presetName.clear();
						g_editLoaded = false;
					}
					g_status = msg;
					RenderApplyBar();
					return;
				}
			}
			SetNextItemWidth(500.0f);
			if (InputText("Description", g_desc, sizeof(g_desc))) {
				g_editDirty = true;
			}
			SetNextItemWidth(500.0f);
			if (InputText("Tags", g_tags, sizeof(g_tags))) {
				g_editDirty = true;
			}

			int users = 0;
			for (auto& [_, npc] : store.npcs) {
				auto r = npc.regions.find(g_region);
				users += (r != npc.regions.end() && r->second == g_presetName) ? 1 : 0;
			}
			int ruleUsers = 0;
			for (auto& r : store.rules) {
				auto p = r.presets.find(g_region);
				ruleUsers += (p != r.presets.end() && p->second == g_presetName) ? 1 : 0;
			}
			TextDisabled("Used by %d NPC(s) and %d rule(s). Everything you do not set keeps your normal physics.", users, ruleUsers);

			SeparatorText(CbpcLabel(g_region).c_str());
			if (RadioButton("Simple", !g_advanced)) {
				g_advanced = false;
			}
			SameLine();
			if (RadioButton("Advanced", g_advanced)) {
				g_advanced = true;
			}
			HelpMarker("Simple: a few sliders that scale your normal values.\nAdvanced: every CBPC parameter, as exact value, +/- normal or x normal. Both can be used together.");
			if (g_advanced) {
				RenderAdvanced();
			} else {
				RenderSimple();
			}

			if (CollapsingHeader((SmpLabel(g_region) + "###smpsection").c_str())) {
				RenderSmp();
			}
			if (CollapsingHeader("Collision")) {
				RenderCollision();
			}
			if (CollapsingHeader("Share (export / import)")) {
				ExportImport();
			}
			RenderApplyBar();
			NBCPP_TRY_END("UI Presets")
		}

		// ------------------------------------------------------------ rules tab
		int g_ruleSel{ -1 };
		char g_ruleName[64]{};
		char g_races[512]{}, g_factions[512]{}, g_keywords[512]{}, g_ruleNpcs[512]{}, g_bases[512]{}, g_morph[64]{};
		bool g_rulesDirty{ false };

		std::string JoinList(const std::vector<std::string>& v)
		{
			std::string s;
			for (auto& x : v) {
				s += (s.empty() ? "" : ", ") + x;
			}
			return s;
		}

		void LoadRuleBuffers(const NBCPP::Rule& r)
		{
			std::snprintf(g_ruleName, sizeof(g_ruleName), "%s", r.name.c_str());
			std::snprintf(g_races, sizeof(g_races), "%s", JoinList(r.races).c_str());
			std::snprintf(g_factions, sizeof(g_factions), "%s", JoinList(r.factions).c_str());
			std::snprintf(g_keywords, sizeof(g_keywords), "%s", JoinList(r.keywords).c_str());
			std::snprintf(g_ruleNpcs, sizeof(g_ruleNpcs), "%s", JoinList(r.npcs).c_str());
			std::snprintf(g_bases, sizeof(g_bases), "%s", JoinList(r.actorBases).c_str());
			std::snprintf(g_morph, sizeof(g_morph), "%s", r.bodyMorph ? r.bodyMorph->morph.c_str() : "");
		}

		// 1.5: 0 any, 1 futa only, 2 no futa
		bool FutaCombo(const char* a_label, int& a_value)
		{
			static const char* items[] = { "any", "futa only", "no futa" };
			bool ch = false;
			SetNextItemWidth(130.0f);
			if (BeginCombo(a_label, items[std::clamp(a_value, 0, 2)])) {
				for (int i = 0; i < 3; ++i) {
					if (Selectable(items[i], i == a_value)) {
						a_value = i;
						ch = true;
					}
				}
				EndCombo();
			}
			if (IsItemHovered()) {
				SetTooltip("Futa = female with schlong bones (found when she loads; %d known). 'futa only' matches nobody until one is found.", Futa::Count());
			}
			return ch;
		}

		bool TriState(const char* a_label, std::optional<bool>& a_v, const char* a_tip)
		{
			const char* items[] = { "any", "yes", "no" };
			int cur = !a_v ? 0 : (*a_v ? 1 : 2);
			bool changed = false;
			SetNextItemWidth(90.0f);
			if (BeginCombo(a_label, items[cur])) {
				for (int i = 0; i < 3; ++i) {
					if (Selectable(items[i], i == cur)) {
						a_v = i == 0 ? std::nullopt : std::optional<bool>(i == 1);
						changed = true;
					}
				}
				EndCombo();
			}
			Tip(a_tip);
			return changed;
		}

		bool ListInput(const char* a_label, char* a_buf, std::size_t a_size, std::vector<std::string>& a_list, const char* a_tip, int a_pick = -1)
		{
			bool ch = false;
			SetNextItemWidth(420.0f);
			if (InputText(a_label, a_buf, a_size)) {
				a_list.clear();
				for (auto& x : Util::SplitList(a_buf)) {
					auto t = Util::Trim(x);
					if (!t.empty()) {
						a_list.push_back(t);
					}
				}
				ch = true;
			}
			Tip(a_tip);
			if (a_pick >= 0) {
				// dropdown with what exists in the game; typing stays possible
				SameLine();
				ch |= ListPicker(a_label, a_pick, a_buf, a_size, a_list);
			}
			return ch;
		}

		void __stdcall RenderRules()
		{
			NBCPP_TRY_BEGIN
			if (!UI::AdvancedPage("Advanced Distribute Preset Rules: give presets to groups of NPCs by race, faction, weight, keyword ... For most people Simple Distribute Presets does this more easily.")) {
				return;
			}
			auto& store = Store::Get();
			std::lock_guard g(store.lock);
			EnsureLoaded();
			auto& lib = PresetLibrary::Get();

			TextWrapped("Rules give presets to many NPCs at once (e.g. all women in heavy armor factions, all Nords, everybody heavier than 70). "
						"An NPC assignment (Assign NPC Preset Directly tab) always wins over rules. Of several matching rules the highest priority wins per region.");
			if (!Config().rulesEnabled) {
				TextColored(kYellow, "Rules are off in settings.");
			}
			if (store.userRulesBroken) {
				TextColored(kRed, "UserRules.json has an error - fix it (see log) or delete it; NBCPP will not overwrite it.");
			}

			if (BeginTable("nbcpp_rules", 5, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
				TableSetupColumn("On", ImGuiTableColumnFlags_WidthFixed, 30.0f);
				TableSetupColumn("Rule");
				TableSetupColumn("Prio", ImGuiTableColumnFlags_WidthFixed, 40.0f);
				TableSetupColumn("Presets");
				TableSetupColumn("From", ImGuiTableColumnFlags_WidthFixed, 130.0f);
				TableHeadersRow();
				for (int i = 0; i < static_cast<int>(store.rules.size()); ++i) {
					auto& r = store.rules[i];
					const bool isUser = r.source == "UserRules.json";
					PushID(i);
					TableNextRow();
					TableNextColumn();
					bool on = store.RuleOn(r);
					if (Checkbox("##on", &on)) {
						store.SetRuleOn(r, on);
						g_rulesDirty = true;
					}
					Tip(isUser ? "On / off (saved with Save rules)" : "Rule packs are never changed: your on / off choice is saved in UserRules.json.");
					TableNextColumn();
					if (Selectable(r.name.c_str(), g_ruleSel == i, ImGuiSelectableFlags_SpanAllColumns)) {
						g_ruleSel = i;
						LoadRuleBuffers(r);
					}
					TableNextColumn();
					TextS(std::to_string(r.priority));
					TableNextColumn();
					TextS(Summary(r.presets));
					TableNextColumn();
					TextDisabled("%s", isUser ? "yours" : r.source.c_str());
					PopID();
				}
				EndTable();
			}
			if (Button("New rule")) {
				NBCPP::Rule r;
				r.source = "UserRules.json";
				r.name = std::format("Rule {}", store.rules.size() + 1);
				r.sex = "female";
				store.rules.push_back(r);
				g_ruleSel = static_cast<int>(store.rules.size()) - 1;
				LoadRuleBuffers(store.rules.back());
				g_rulesDirty = true;
			}
			if (g_ruleSel >= 0 && g_ruleSel < static_cast<int>(store.rules.size())) {
				SameLine();
				if (Button("Duplicate")) {
					NBCPP::Rule r = store.rules[g_ruleSel];
					r.source = "UserRules.json";
					r.name += " copy";
					r.raw = Json::Value::MakeObject();
					store.rules.push_back(r);
					g_ruleSel = static_cast<int>(store.rules.size()) - 1;
					LoadRuleBuffers(store.rules.back());
					g_rulesDirty = true;
				}
				Tip("Copies the rule into your own rules (also works for rules from rule packs).");
			}
			SameLine();
			if (Button("Save rules")) {
				std::string msg;
				if (store.SaveUserRules(msg)) {
					g_rulesDirty = false;
					g_status = "Rules saved to UserRules.json.";
					Apply::NotifyEdited();
					if (!Config().autoApply) {
						g_status += " Press Apply to use them.";
					}
				} else {
					g_status = msg;
				}
			}
			if (g_rulesDirty) {
				SameLine();
				TextColored(kYellow, "unsaved");
			}

			if (g_ruleSel >= 0 && g_ruleSel < static_cast<int>(store.rules.size())) {
				auto& r = store.rules[g_ruleSel];
				const bool isUser = r.source == "UserRules.json";
				SeparatorText(("Rule: " + r.name).c_str());
				if (!isUser) {
					TextColored(kYellow, "From rule pack %s: read only. Use Duplicate to make your own version.", r.source.c_str());
				}
				BeginDisabled(!isUser);
				bool ch = false;
				SetNextItemWidth(300.0f);
				if (InputText("Name", g_ruleName, sizeof(g_ruleName))) {
					r.name = g_ruleName;
					ch = true;
				}
				SetNextItemWidth(200.0f);
				ch |= SliderInt("Priority", &r.priority, 0, 39);
				Tip("0..39. When several rules match one NPC, the highest priority decides that region.");

				SeparatorText("Who");
				const char* sexes[] = { "any", "female", "male" };
				int sex = r.sex == "female" ? 1 : r.sex == "male" ? 2 : 0;
				SetNextItemWidth(120.0f);
				if (BeginCombo("Sex", sexes[sex])) {
					for (int i = 0; i < 3; ++i) {
						if (Selectable(sexes[i], i == sex)) {
							r.sex = i == 0 ? "" : sexes[i];
							ch = true;
						}
					}
					EndCombo();
				}
				SameLine();
				ch |= TriState("Player", r.player, "yes = only you, no = everybody except you");
				SameLine();
				ch |= TriState("Follower", r.follower, "Current followers (player teammates)");
				SameLine();
				ch |= TriState("Unique", r.unique, "Named unique NPCs (not generic bandits / guards)");
				ch |= FutaCombo("Futa##rule", r.futa);
				ch |= ListInput("Races", g_races, sizeof(g_races), r.races, "Race names (e.g. Nord, Imperial) or Plugin.esp|FormID, comma separated. Any of them. + = pick from your game.", kPickRaces);
				ch |= ListInput("Factions", g_factions, sizeof(g_factions), r.factions, "Plugin.esp|FormID, comma separated. Member of any of them. + = pick from your game.", kPickFactions);
				ch |= ListInput("Keywords", g_keywords, sizeof(g_keywords), r.keywords, "Keyword editor IDs (e.g. ActorTypeNPC) or Plugin.esp|FormID. NPC or its race has any of them. + = pick.", kPickKeywords);
				ch |= ListInput("NPCs", g_ruleNpcs, sizeof(g_ruleNpcs), r.npcs, "Specific NPC references: Plugin.esp|FormID (the ID shown in the Assign NPC Preset Directly tab). + = characters near you.", kPickNpcs);
				ch |= ListInput("Actor bases", g_bases, sizeof(g_bases), r.actorBases, "NPC base records: Plugin.esp|FormID. Catches every copy of a generic NPC. + = bases of characters near you.", kPickBases);

				SeparatorText("Body (checked while playing)");
				bool useW = r.weightMin.has_value() || r.weightMax.has_value();
				if (Checkbox("Weight", &useW)) {
					if (useW) {
						r.weightMin = 0.0f;
						r.weightMax = 100.0f;
					} else {
						r.weightMin.reset();
						r.weightMax.reset();
					}
					ch = true;
				}
				Tip("NPC weight slider 0..100 (thin..heavy).");
				if (useW) {
					float lo = r.weightMin.value_or(0.0f), hi = r.weightMax.value_or(100.0f);
					SameLine();
					SetNextItemWidth(150.0f);
					if (SliderFloat("min##w", &lo, 0.0f, 100.0f, "%.0f")) {
						r.weightMin = lo;
						ch = true;
					}
					SameLine();
					SetNextItemWidth(150.0f);
					if (SliderFloat("max##w", &hi, 0.0f, 100.0f, "%.0f")) {
						r.weightMax = hi;
						ch = true;
					}
				}
				bool useM = r.bodyMorph.has_value();
				if (Checkbox("Body morph", &useM)) {
					if (useM) {
						r.bodyMorph = NBCPP::BodyMorphCond{ "Breasts", 0.5f, 10.0f };
						std::snprintf(g_morph, sizeof(g_morph), "Breasts");
					} else {
						r.bodyMorph.reset();
					}
					ch = true;
				}
				Tip("Optional soft link to BodySlide morphs set by OBody / RaceMenu / BodyGen (needs RaceMenu's NiOverride). Not needed for anything else.");
				if (useM && r.bodyMorph) {
					SameLine();
					SetNextItemWidth(150.0f);
					if (InputText("morph##m", g_morph, sizeof(g_morph))) {
						r.bodyMorph->morph = Util::Trim(g_morph);
						ch = true;
					}
					Tip("Morph name as in BodySlide, e.g. Breasts, BreastsSH, Butt, BigButt. The value is the sum of all morph keys.");
					SameLine();
					SetNextItemWidth(110.0f);
					ch |= InputFloat("min##m", &r.bodyMorph->min, 0.0f, 0.0f, "%.2f");
					SameLine();
					SetNextItemWidth(110.0f);
					ch |= InputFloat("max##m", &r.bodyMorph->max, 0.0f, 0.0f, "%.2f");
				}
				if (r.IsRuntime()) {
					TextDisabled("Weight / morph rules are checked %g s after an NPC loads; then CBPC reloads once.", Config().runtimeRuleDelaySeconds);
				}

				SeparatorText("Presets");
				for (auto& region : Config().regions) {
					PushID(region.name.c_str());
					std::string cur;
					if (auto it = r.presets.find(region.name); it != r.presets.end()) {
						cur = it->second;
					}
					SetNextItemWidth(260.0f);
					if (BeginCombo(region.name.c_str(), cur.empty() ? kNone : cur.c_str())) {
						if (Selectable(kNone, cur.empty())) {
							r.presets.erase(region.name);
							ch = true;
						}
						for (auto& n : lib.Names(region.name)) {
							if (Selectable(n.c_str(), n == cur)) {
								r.presets[region.name] = n;
								ch = true;
							}
						}
						EndCombo();
					}
					PopID();
				}
				TextDisabled("CBPC condition: %s", r.NativeConditions().c_str());
				EndDisabled();
				if (isUser) {
					if (Button("Delete rule")) {
						store.rules.erase(store.rules.begin() + g_ruleSel);
						g_ruleSel = -1;
						g_rulesDirty = true;
					}
				}
				if (ch) {
					g_rulesDirty = true;
				}
			}
			RenderApplyBar();
			NBCPP_TRY_END("UI Rules")
		}

		// ------------------------------------------------------------ inspect tab
		void __stdcall RenderInspect()
		{
			NBCPP_TRY_BEGIN
			if (!UI::AdvancedPage("Troubleshoot: Inspect Body Physics shows exactly which mod and which file moves each body part of an NPC. For finding conflicts.")) {
				return;
			}
			auto& store = Store::Get();
			{
				std::lock_guard g(store.lock);
				EnsureLoaded();
				TextWrapped("Shows what moves each body part of an NPC: CBPC (with every config file that changes it), SMP files and bones, collision. "
							"The test buttons switch one system off for a few seconds so you can see who moves what.");
				RenderNpcPicker("nbcpp_inspect_nearby");
			}
			if (!g_hasTarget) {
				TextDisabled("Choose an NPC.");
				return;
			}
			if (Button(("Inspect " + g_target.name).c_str())) {
				Inspect::Request(g_target.key);
			}
			auto rep = Inspect::Get();
			if (!rep.ready || rep.key != g_target.key) {
				TextDisabled("Press Inspect.");
				return;
			}
			SameLine();
			if (Button("Save report")) {
				std::string msg;
				Inspect::Save(rep, msg);
				g_status = msg;
				TextWrapped("%s", msg.c_str());
			}
			TextS("Collision config CBPC uses: " + (rep.collisionFile.empty() ? std::string("none") : rep.collisionFile));
			for (auto& n : rep.notes) {
				TextColored(kYellow, "%s", n.c_str());
			}
			if (rep.smpPending) {
				TextDisabled("Asking SMP...");
			}
			auto status = Inspect::TestStatus();
			if (!status.empty()) {
				TextColored(kGreen, "%s", status.c_str());
			}
			for (auto& reg : rep.regions) {
				PushID(reg.name.c_str());
				auto header = std::format("{}  -  {}###reg", reg.name, reg.preset.empty() ? "no NBCPP preset" : reg.preset + " (" + reg.presetFrom + ")");
				if (CollapsingHeader(header.c_str())) {
					if (SmallButton("Test: CBPC off 6s")) {
						Inspect::TestRegion(rep.key, reg.name, 0, 6.0f);
					}
					SameLine();
					if (SmallButton("Test: SMP off 6s")) {
						Inspect::TestRegion(rep.key, reg.name, 1, 6.0f);
					}
					SameLine();
					if (SmallButton("Test: both off 6s")) {
						Inspect::TestRegion(rep.key, reg.name, 2, 6.0f);
					}
					for (auto& n : reg.notes) {
						TextColored(kYellow, "%s", n.c_str());
					}
					if (reg.aliases.empty()) {
						TextDisabled("CBPC: nothing.");
					}
					for (auto& a : reg.aliases) {
						std::string nodes;
						for (auto& n : a.nodes) {
							nodes += (nodes.empty() ? "" : ", ") + n;
						}
						if (TreeNode(std::format("CBPC {}  ->  {}", a.alias, nodes.empty() ? "no node for this NPC" : nodes).c_str())) {
							std::string files;
							for (auto& f : a.files) {
								files += (files.empty() ? "" : "  >  ") + f;
							}
							TextWrapped("Files (later wins): %s", files.c_str());
							if (BeginTable("vals", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
								TableSetupColumn("Parameter", ImGuiTableColumnFlags_WidthFixed, 170.0f);
								TableSetupColumn("Weight 100 / 0", ImGuiTableColumnFlags_WidthFixed, 150.0f);
								TableSetupColumn("Set by");
								TableHeadersRow();
								for (auto& [p, s] : a.values) {
									TableNextRow();
									TableNextColumn();
									TextS(p);
									Tip(ParamHelp(p));
									TableNextColumn();
									TextS(Util::FormatFloat(s.value.w100) + " / " + Util::FormatFloat(s.value.w0));
									TableNextColumn();
									if (Util::IStartsWith(s.file, "CBPConfig_NBCPP_")) {
										TextColored(kGreen, "%s", s.file.c_str());
									} else {
										TextS(s.file);
									}
								}
								EndTable();
							}
							TreePop();
						}
					}
					if (!reg.smpBones.empty()) {
						std::string bones, files;
						for (auto& b : reg.smpBones) {
							bones += (bones.empty() ? "" : ", ") + b;
						}
						for (auto& f : reg.smpFiles) {
							files += (files.empty() ? "" : ", ") + f;
						}
						TextWrapped("SMP bones: %s", bones.c_str());
						TextWrapped("SMP files: %s", files.c_str());
					} else if (!rep.smpPending) {
						TextDisabled("SMP: nothing.");
					}
					if (!reg.collisionNodes.empty()) {
						std::string nodes;
						for (auto& n : reg.collisionNodes) {
							nodes += (nodes.empty() ? "" : ", ") + n;
						}
						TextWrapped("Collision nodes: %s", nodes.c_str());
					}
				}
				PopID();
			}
			if (!rep.smpFiles.empty() && CollapsingHeader("All SMP physics files of this NPC")) {
				for (auto& f : rep.smpFiles) {
					BulletText("%s", f.c_str());
				}
			}
			NBCPP_TRY_END("UI Inspect")
		}

		// ------------------------------------------------------------ settings / status tab
		void __stdcall RenderSettings()
		{
			NBCPP_TRY_BEGIN
			if (!UI::AdvancedPage("Settings: priorities, delays, debug log and the full status of NBCPP. Turning NBCPP on / off is also on the Dashboard.")) {
				return;
			}
			auto& store = Store::Get();
			std::lock_guard g(store.lock);
			EnsureLoaded();
			auto& cfg = Config();

			SeparatorText("NBCPP on / off");
			if (cfg.enabled) {
				TextColored(kGreen, "NBCPP is ON.");
				SameLine();
				if (Button("Disable NBCPP (back to normal physics)")) {
					g_status = Apply::SetEnabled(false);
				}
			} else {
				TextColored(kYellow, "NBCPP is OFF: all its files are removed, everybody has your normal CBPC / SMP physics.");
				SameLine();
				if (Button("Enable NBCPP")) {
					g_status = Apply::SetEnabled(true);
				}
			}
			Tip("Your presets, NPC list and rules are kept. Turning it on again restores everything.");

			SeparatorText("Settings (saved to NBCPP\\Settings.ini - survives updates)");
			bool ch = false;
			int hotkey = static_cast<int>(cfg.disableHotkey);
			SetNextItemWidth(120.0f);
			if (InputInt("On/off hotkey (scan code, 0 = none)", &hotkey, 0, 0)) {
				cfg.disableHotkey = static_cast<std::uint32_t>(std::clamp(hotkey, 0, 255));
				ch = true;
			}
			Tip("DirectX scan code. Examples: 87 = F11, 88 = F12, 199 = Home, 207 = End, 210 = Insert. 0 = no hotkey.");
			ch |= Checkbox("Apply automatically while editing", &cfg.autoApply);
			Tip("Every change in the menu is applied after a short pause (CBPC reloads each time).");
			ch |= Checkbox("Rules", &cfg.rulesEnabled);
			SameLine();
			ch |= Checkbox("Body morph rules (needs RaceMenu)", &cfg.bodyMorphRules);
			ch |= Checkbox("SMP presets", &cfg.smpEnabled);
			SameLine();
			ch |= Checkbox("SMP: apply when NPCs load / change clothes", &cfg.smpAutoApply);
			ch |= Checkbox("SMP: leave genitals to Schlong Physics Swapper", &cfg.smpSkipGenitalsWithSPS);
			Tip("On: NBCPP never touches genital SMP while SPS is installed (use Export SMP xml to tune soft for everybody).\n"
				"Off = follow SPS: NBCPP tunes the genital SMP file each NPC uses. It never switches CBPC / SMP itself and stops for an NPC\n"
				"when another mod keeps switching the file back. Test it on yourself first.");
			ch |= Checkbox("Collision presets", &cfg.collisionEnabled);
			ch |= Checkbox("Debug log", &cfg.debugLog);
			SetNextItemWidth(160.0f);
			ch |= SliderFloat("SMP delay after load (s)", &cfg.smpApplyDelaySeconds, 1.0f, 60.0f, "%.0f");
			SetNextItemWidth(160.0f);
			ch |= SliderFloat("Weight / morph rule delay (s)", &cfg.runtimeRuleDelaySeconds, 2.0f, 60.0f, "%.0f");
			if (ch) {
				std::string msg;
				SaveUserSettings(msg);
				g_status = msg;
			}
			TextDisabled("Priorities and regions: edit NBCPP\\Settings.ini (see NBCPP.ini for the explanation).");

			SeparatorText("Environment");
			if (auto cbpc = CBPC::GetInterface()) {
				TextColored(kGreen, "CBPC %s.%s found (API build %u). NBCPP needs CBPC 1.8.0 or newer (conditional configs).",
					cbpc->GetVersion(), cbpc->GetVersionMinor(), cbpc->getBuildNumber());
			} else {
				TextColored(kRed, "CBPC not found - NBCPP needs CBPC (CBP Physics) 1.8.0+.");
			}
			auto line = [](bool ok, const char* good, const char* bad) {
				if (ok) {
					TextColored(kGreen, "%s", good);
				} else {
					TextColored(kYellow, "%s", bad);
				}
			};
			line(Env::FSMPLoaded(), "Faster HDT-SMP found.", "Faster HDT-SMP not found - SMP part of presets is not used (fine if you do not use SMP).");
			if (Env::FSMPLoaded()) {
				line(Env::ScriptExists("DynamicHDT"), "DynamicHDT script found.", "DynamicHDT.pex not found - per-NPC SMP needs a FSMP version that ships it.");
			}
			line(Env::ScriptExists("NiOverride"), "RaceMenu / NiOverride found (body morph rules possible).", "NiOverride not found - body morph rules match nobody (everything else works).");
			if (Env::SPSLoaded()) {
				TextColored(kGreen, "Schlong Physics Swapper found - genital SMP is left to it (setting above).");
			}
			if (Env::OldNbppLoaded()) {
				TextColored(kRed, "The old NBPP mod is still active - disable it, both change the same physics.");
			}

			SeparatorText("Status");
			TextS(std::format("Presets: {}   NPCs: {}   Rules: {}   CBPC aliases: {}   Regions: {}",
				PresetLibrary::Get().Count(), store.npcs.size(), store.rules.size(), CbpcData::Get().knownAliases.size(), cfg.regions.size()));
			TextS(std::format("SMP: {}   NPCs using NBCPP physics files: {}", SMP::Available() ? "active" : "inactive", SMP::ActiveOverrides()));
			TextWrapped("%s", SMP::LastStatus().c_str());
			auto files = Apply::GeneratedFiles();
			if (TreeNode(std::format("NBCPP files in Data\\SKSE\\Plugins: {}", files.size()).c_str())) {
				for (auto& f : files) {
					BulletText("%s", f.c_str());
				}
				TreePop();
			}
			TextDisabled("Log: Documents\\My Games\\Skyrim Special Edition\\SKSE\\NBCPP.log");

			if (Button("Reload all NBCPP files")) {
				RequestReload();
			}
			SameLine();
			if (Button("Write diagnostic report")) {
				g_status = WriteReport();
			}
			Tip("Writes Data\\SKSE\\Plugins\\NBCPP\\Report.txt (MO2: Overwrite). Send it with a bug report.");
			SameLine();
			if (Button("Remove old NBPP files")) {
				g_status = Apply::RemoveOldNbppFiles();
			}
			Tip("Deletes CBPConfig_NBPP_*.txt files made by the old NBPP mod (only files with its marker).");
			SameLine();
			if (Button("Clear issue list")) {
				Log::ClearRecent();
			}
			if (!g_status.empty()) {
				TextWrapped("%s", g_status.c_str());
			}

			SeparatorText("Recent issues (newest first)");
			auto recent = Log::Recent();
			if (recent.empty()) {
				TextColored(kGreen, "No issues.");
			}
			for (auto it = recent.rbegin(); it != recent.rend(); ++it) {
				TextColored(it->error ? kRed : kYellow, "%s %s", it->time.c_str(), it->code.c_str());
				SameLine();
				TextWrapped("%s", it->message.c_str());
			}
			NBCPP_TRY_END("UI Settings")
		}

		// ------------------------------------------------------------ help tab
		void __stdcall RenderHelp()
		{
			NBCPP_TRY_BEGIN
			{
				std::lock_guard g(Store::Get().lock);
				EnsureLoaded();
			}
			if (g_guide.empty()) {
				TextColored(kYellow, "Help\\Guide.txt not found (Data\\SKSE\\Plugins\\NBCPP\\Help).");
				return;
			}
			RenderGuideLines(g_guide);  // short: tabs + quick start
			if (!g_guideFull.empty()) {
				Spacing();
				SeparatorText("Full guide - every detail, so you do not need Nexus");
				RenderGuideLines(g_guideFull);
			}
			NBCPP_TRY_END("UI Help")
		}
	}

	std::string WriteReport()
	{
		std::ostringstream out;
		NBCPP_TRY_BEGIN
		auto& store = Store::Get();
		std::lock_guard g(store.lock);
		out << "# " << kMarker << " - NBCPP diagnostic report\n";
		out << "NBCPP " << SKSE::PluginDeclaration::GetSingleton()->GetVersion().string() << "\n";
		out << "Game runtime: " << REL::Module::get().version().string() << "\n";
		out << Env::Describe() << "\n";
		if (auto cbpc = CBPC::GetInterface()) {
			out << "CBPC " << cbpc->GetVersion() << " build " << cbpc->getBuildNumber() << "\n";
		} else {
			out << "CBPC API not found\n";
		}
		const auto& cfg = Config();
		out << std::format("Settings: enabled {}, priority {}/{}, collision {} ({}), rules {} (morph {}), SMP {} auto {} delay {} skipSPS {}, autoApply {}\n",
			cfg.enabled, cfg.priority, cfg.rulePriority, cfg.collisionEnabled, cfg.collisionPriority, cfg.rulesEnabled, cfg.bodyMorphRules,
			cfg.smpEnabled, cfg.smpAutoApply, cfg.smpApplyDelaySeconds, cfg.smpSkipGenitalsWithSPS, cfg.autoApply);
		auto& data = CbpcData::Get();
		out << std::format("CBPC files: {} master, {} bounce, {} collision\n", data.masterFiles, data.bounce.size(), data.collision.size());
		out << "\n[Regions]\n";
		for (auto& r : cfg.regions) {
			out << r.name << ": aliases = ";
			for (auto& a : data.AliasesForRegion(r.name)) {
				out << a << " ";
			}
			out << "| collision = ";
			for (auto& n : data.CollisionNodesForRegion(r.name)) {
				out << n << "; ";
			}
			out << "\n";
		}
		out << "\n[Presets]\n";
		for (auto& [region, m] : PresetLibrary::Get().presets) {
			for (auto& [name, p] : m) {
				out << region << "/" << name << (p.builtin ? " shipped" : "") << (p.user ? " user" : "")
					<< " parts=" << p.cbpc.size() << " simple=" << (p.simple.IsNeutral() ? "neutral" : "set")
					<< " smp=" << (p.smp.IsNeutral() ? "neutral" : p.smp.Signature()) << " collision=" << p.collision.size() << "\n";
			}
		}
		out << "\n[NPCs]\n";
		for (auto& [key, npc] : store.npcs) {
			out << key << " = " << npc.name << " | " << Summary(npc.regions) << "\n";
		}
		out << "\n[Rules]\n";
		for (auto& r : store.rules) {
			out << r.Id() << (store.RuleOn(r) ? " on" : " off") << " prio " << r.priority
				<< " | " << r.NativeConditions() << (r.IsRuntime() ? " + runtime" : "") << " | " << Summary(r.presets) << "\n";
		}
		out << "\n[Generated files]\n";
		for (auto& f : Apply::GeneratedFiles()) {
			out << f << "\n";
		}
		out << "\n[SMP]\n" << SMP::LastStatus() << "\nactive overrides: " << SMP::ActiveOverrides() << "\n";
		out << "\n[Last apply]\n" << Apply::LastStatus() << "\n";
		out << "\n[Recent issues]\n";
		for (auto& e : Log::Recent()) {
			out << e.time << " " << e.code << " " << e.message << "\n";
		}
		NBCPP_TRY_END("WriteReport")
		std::string err;
		auto path = kRootDir / "Report.txt";
		if (!Util::IsOursOrMissing(path, kMarker)) {
			return "Report.txt exists and is not from NBCPP.";
		}
		if (!Util::WriteTextAtomic(path, out.str(), err)) {
			Log::Issue(Log::Code::E003_WriteFailed, err);
			return "Could not write report: " + err;
		}
		return "Report written to Data\\SKSE\\Plugins\\NBCPP\\Report.txt (MO2: Overwrite).";
	}

	namespace
	{
		std::map<std::string, PageFn> g_pages;
		// id -> tab name, in menu order
		const std::pair<const char*, const char*> kPageOrder[] = {
			{ "dashboard", "Dashboard" },
			{ "npcs", "Assign NPC Preset Directly" },
			{ "distribute", "Simple Distribute Presets" },
			{ "rules", "Advanced Distribute Preset Rules" },
			{ "presets", "Edit CBPC Presets" },
			{ "shape", "Adaptive Physics to Shape" },
			{ "lab", "SMP Editor" },
			{ "gt", "Softbody and OStim" },
			{ "reset", "(Auto) Reset Physics" },
			{ "troubleshoot", "Troubleshoot: Simple Info" },
			{ "selftest", "Troubleshoot: Self Tests" },
			{ "inspect", "Troubleshoot: Inspect Body Physics" },
			{ "performance", "Performance" },
			{ "backups", "Backups" },
			{ "settings", "Settings" },
			{ "help", "Help" },
		};
	}

	void AddPage(const char* a_id, PageFn a_fn)
	{
		g_pages[a_id] = a_fn;
	}

	bool AdvancedOn()
	{
		return Config().showAdvanced;
	}

	void AdvancedToggle()
	{
		auto& cfg = Config();
		if (Checkbox("Show advanced settings", &cfg.showAdvanced)) {
			std::string msg;
			SaveUserSettings(msg);
			UpdateMenuLayout();  // 1.8: new menu shows / hides its advanced pages
		}
		SameLine();
		TextDisabled(cfg.showAdvanced ? "(everything is shown)" : "(off = only the basics)");
	}

	bool AdvancedPage(const char* a_intro)
	{
		if (AdvancedOn()) {
			return true;
		}
		TextWrapped("%s", a_intro);
		Spacing();
		TextColored(kGrey, "This is an advanced page. You do not need it for normal use.");
		AdvancedToggle();
		return false;
	}

	void AdvancedHint(const char* a_what)
	{
		if (!AdvancedOn()) {
			TextDisabled("More options (%s): tick 'Show advanced settings' on the Dashboard.", a_what);
		}
	}

	void Register()
	{
		if (!SKSEMenuFramework::IsInstalled()) {
			Log::Issue(Log::Code::W105_MenuFrameworkMissing, "SKSE Menu Framework not installed - no in-game menu (files, console commands and rules still work)");
			return;
		}
		SKSEMenuFramework::SetSection("NBCPP");
		// collect every page, then add them in the order a player uses them
		AddPage("npcs", RenderNpcs);
		AddPage("presets", RenderPresets);
		AddPage("rules", RenderRules);
		AddPage("inspect", RenderInspect);
		AddPage("settings", RenderSettings);
		AddPage("help", RenderHelp);
		RegisterExtras();
		RegisterExtras2();
		RegisterLab();
		RegisterQuickDistribute();
		RegisterPerformanceBackups();
		RegisterReset();
		RegisterHome();  // 1.8: Quick Setup, Live Preview Panel, Other Physics Mods + the live window
		// classic menu: the 1.7 tab list in the order a player uses them, the 1.8 pages at the end
		std::vector<std::pair<std::string, std::string>> classic;
		for (auto& [id, title] : kPageOrder) {
			if (!g_pages.count(id)) {
				Log::Info(std::string("Menu: page '") + id + "' missing");
				continue;
			}
			classic.push_back({ id, title });
		}
		classic.push_back({ "live", "Live Preview Panel" });
		classic.push_back({ "othermods", "Other Physics Mods" });
		for (auto& page : g_pages) {  // a page not in any list still shows up (at the end)
			const std::string pid = page.first;  // plain name: no structured binding captured by the lambda
			const bool listed = std::any_of(classic.begin(), classic.end(), [&pid](const std::pair<std::string, std::string>& c) { return c.first == pid; }) || pid == "quick";
			if (!listed) {
				classic.push_back({ pid, pid });
			}
		}
		AddMenuItems(g_pages, classic);
		g_pages.clear();
		Log::Info(std::string("Menu registered in SKSE Menu Framework (") + (Config().newMenu ? "new" : "classic") + " menu)");
	}
}
