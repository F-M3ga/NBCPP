// SKSE Menu Framework pages added in 1.4: "Quick distribute", "Performance", "Backups", the Notifications part of
// "Troubleshoot" and the dropdown pickers of the Advanced Distribute Preset Rules tab.
#include "UI.h"
#include "Apply.h"
#include "Backup.h"
#include "Config.h"
#include "Data.h"
#include "Distribute.h"
#include "Engines.h"
#include "Game.h"
#include "Log.h"
#include "Notify.h"
#include "Papyrus.h"
#include "Perf.h"
#include "Presets.h"
#include "Conditions.h"
#include "SMP.h"
#include "Shape.h"
#include "Util.h"

#include "SKSEMenuFramework.h"

namespace NBCPP::UI
{
	namespace
	{
		using namespace ImGuiMCP;
		using Clock = std::chrono::steady_clock;

		const ImVec4 kYellow{ 1.0f, 0.8f, 0.2f, 1.0f };
		const ImVec4 kRed{ 1.0f, 0.4f, 0.4f, 1.0f };
		const ImVec4 kGreen{ 0.45f, 1.0f, 0.45f, 1.0f };
		const ImVec4 kGrey{ 0.6f, 0.6f, 0.6f, 1.0f };
		const ImVec4 kAccent{ 0.55f, 0.75f, 1.0f, 1.0f };

		void Tip(const std::string& text)
		{
			if (!text.empty() && IsItemHovered()) {
				SetTooltip("%s", text.c_str());
			}
		}

		void Wrapped(const ImVec4& c, const std::string& s)
		{
			PushStyleColor(ImGuiCol_Text, c);
			TextWrapped("%s", s.c_str());
			PopStyleColor();
		}

		void TextS(const std::string& s) { TextUnformatted(s.c_str()); }

		// text set by main thread jobs, read by the menu
		std::mutex g_textLock;
		std::string g_distMsg, g_perfMsg, g_backupMsg, g_notifyMsg;

		void SetText(std::string& a_target, const std::string& a_value)
		{
			std::lock_guard l(g_textLock);
			a_target = a_value;
		}

		std::string GetText(const std::string& a_src)
		{
			std::lock_guard l(g_textLock);
			return a_src;
		}

		std::vector<std::string> PresetNames(const std::string& a_region)
		{
			auto& store = Store::Get();
			std::lock_guard g(store.lock);
			return PresetLibrary::Get().Names(a_region);
		}

		bool PresetCombo(const char* a_label, const std::string& a_region, std::string& a_value, float a_width, const char* a_empty)
		{
			bool ch = false;
			SetNextItemWidth(a_width);
			if (BeginCombo(a_label, a_value.empty() ? a_empty : a_value.c_str())) {
				if (Selectable(a_empty, a_value.empty())) {
					a_value.clear();
					ch = true;
				}
				for (auto& n : PresetNames(a_region)) {
					if (Selectable(n.c_str(), n == a_value)) {
						a_value = n;
						ch = true;
					}
				}
				EndCombo();
			}
			return ch;
		}

		void KeyField(const char* a_label, std::uint32_t& a_key, bool& a_ch, const char* a_tip)
		{
			int k = static_cast<int>(a_key);
			SetNextItemWidth(220.0f);
			if (InputInt(a_label, &k, 1, 10)) {
				a_key = static_cast<std::uint32_t>(std::clamp(k, 0, 255));
				a_ch = true;
			}
			Tip(a_tip);
			SameLine();
			TextDisabled("%s", KeyNameOf(a_key).c_str());
		}

		std::string JoinList(const std::vector<std::string>& v)
		{
			std::string s;
			for (auto& x : v) {
				s += (s.empty() ? "" : ", ") + x;
			}
			return s;
		}

		// ============================================================ pickers (Rules + Quick distribute)
		struct PickItem
		{
			std::string value, label;
		};
		std::mutex g_pickLock;
		std::array<std::vector<PickItem>, kPickCount> g_pickItems;
		std::array<bool, kPickCount> g_pickReady{};
		std::array<Clock::time_point, kPickCount> g_pickTime{};
		std::map<std::string, std::array<char, 64>> g_pickFilter;

		std::string FormKey(const RE::TESForm* a_form)
		{
			if (!a_form) {
				return {};
			}
			const auto id = a_form->GetFormID();
			auto file = a_form->GetFile(0);
			if (!file || (id >> 24) == 0xFF) {
				return std::format("{:08X}", id);
			}
			std::string fileName{ file->GetFilename() };
			if (fileName.empty() || fileName.find_first_of("()[]{}#=,|") != std::string::npos) {
				return std::format("{:08X}", id);
			}
			const std::uint32_t local = (id >> 24) == 0xFE ? (id & 0xFFF) : (id & 0xFFFFFF);
			return std::format("{}|{:06X}", fileName, local);
		}

		std::string SafeText(const char* a_s)
		{
			return a_s ? std::string(a_s) : std::string{};
		}

		// main thread: fills the item list of one kind
		void BuildPicks(int a_kind)
		{
			std::vector<PickItem> items;
			auto dh = RE::TESDataHandler::GetSingleton();
			if (a_kind == kPickRaces && dh) {
				for (auto* r : dh->GetFormArray<RE::TESRace>()) {
					if (!r) {
						continue;
					}
					const auto name = SafeText(r->GetFullName());
					const auto edid = SafeText(r->GetFormEditorID());
					const auto key = FormKey(r);
					if (name.empty() && edid.empty()) {
						continue;
					}
					items.push_back({ key, std::format("{}{}  ({})", name.empty() ? edid : name, !edid.empty() && edid != name ? " [" + edid + "]" : "", key) });
				}
			} else if (a_kind == kPickFactions && dh) {
				for (auto* f : dh->GetFormArray<RE::TESFaction>()) {
					if (!f) {
						continue;
					}
					const auto name = SafeText(f->GetFullName());
					const auto edid = SafeText(f->GetFormEditorID());
					const auto key = FormKey(f);
					items.push_back({ key, std::format("{}{}  ({})", name.empty() ? (edid.empty() ? std::string("(no name)") : edid) : name, !edid.empty() && edid != name ? " [" + edid + "]" : "", key) });
				}
			} else if (a_kind == kPickKeywords && dh) {
				for (auto* k : dh->GetFormArray<RE::BGSKeyword>()) {
					if (!k) {
						continue;
					}
					const auto edid = SafeText(k->GetFormEditorID());
					const auto key = FormKey(k);
					if (!edid.empty() && SafeConditionArg(edid)) {
						items.push_back({ edid, std::format("{}  ({})", edid, key) });
					} else {
						items.push_back({ key, std::format("(no editor ID)  {}", key) });
					}
				}
			} else if (a_kind == kPickNpcs || a_kind == kPickBases) {
				auto addActor = [&](RE::Actor* a) {
					if (!a) {
						return;
					}
					if (a_kind == kPickNpcs) {
						const auto key = Game::KeyFor(a);
						if (key != "Player" && !Store::IsRuntimeKey(key)) {
							items.push_back({ key, std::format("{}  ({})", Game::NameFor(a), key) });
						}
					} else if (auto base = a->GetActorBase()) {
						const auto key = FormKey(base);
						items.push_back({ key, std::format("{} (base)  ({})", Game::NameFor(a), key) });
					}
				};
				auto player = RE::PlayerCharacter::GetSingleton();
				if (auto lists = RE::ProcessLists::GetSingleton()) {
					for (auto& h : lists->highActorHandles) {
						auto a = h.get().get();
						if (a && a != player) {
							addActor(a);
						}
					}
				}
			}
			std::sort(items.begin(), items.end(), [](auto& a, auto& b) { return Util::Lower(a.label) < Util::Lower(b.label); });
			items.erase(std::unique(items.begin(), items.end(), [](auto& a, auto& b) { return a.value == b.value; }), items.end());
			std::lock_guard l(g_pickLock);
			g_pickItems[static_cast<std::size_t>(a_kind)] = std::move(items);
			g_pickReady[static_cast<std::size_t>(a_kind)] = true;
			g_pickTime[static_cast<std::size_t>(a_kind)] = Clock::now();
		}

		void RequestPicks(int a_kind)
		{
			bool need = false;
			{
				std::lock_guard l(g_pickLock);
				const auto i = static_cast<std::size_t>(a_kind);
				const bool nearby = a_kind == kPickNpcs || a_kind == kPickBases;
				need = !g_pickReady[i] || (nearby && Clock::now() - g_pickTime[i] > std::chrono::seconds(3));
			}
			if (need) {
				Scheduler::Schedule(std::format("ui:pick{}", a_kind), 0.0f, [a_kind]() { BuildPicks(a_kind); });
			}
		}

		// ============================================================ Simple Distribute Presets tab
		Distribute::Settings g_dist;
		bool g_distLoaded{ false };
		int g_groupSel{ -1 };
		char g_gName[64]{}, g_gRaces[512]{}, g_gFactions[512]{}, g_gKeywords[512]{};
		std::mutex g_previewLock;
		Distribute::Preview g_preview;
		bool g_previewValid{ false };

		void LoadGroupBuffers()
		{
			if (g_groupSel < 0 || g_groupSel >= static_cast<int>(g_dist.groups.size())) {
				return;
			}
			const auto& g = g_dist.groups[static_cast<std::size_t>(g_groupSel)];
			std::snprintf(g_gName, sizeof(g_gName), "%s", g.name.c_str());
			std::snprintf(g_gRaces, sizeof(g_gRaces), "%s", JoinList(g.races).c_str());
			std::snprintf(g_gFactions, sizeof(g_gFactions), "%s", JoinList(g.factions).c_str());
			std::snprintf(g_gKeywords, sizeof(g_gKeywords), "%s", JoinList(g.keywords).c_str());
		}

		void SchedulePreview(float a_delay)
		{
			Scheduler::Schedule("ui:distpreview", a_delay, []() {
				auto p = Distribute::MakePreview();
				std::lock_guard l(g_previewLock);
				g_preview = std::move(p);
				g_previewValid = true;
			});
		}

		void SaveDist()
		{
			Distribute::Set(g_dist);
			g_dist = Distribute::Get();  // normalized (unique names, clamped values)
			LoadGroupBuffers();
			SchedulePreview(0.5f);
		}

		bool ListField(const char* a_label, int a_kind, char* a_buf, std::size_t a_size, std::vector<std::string>& a_list, const char* a_tip)
		{
			bool ch = false;
			SetNextItemWidth(360.0f);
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
			SameLine();
			ch |= ListPicker(a_label, a_kind, a_buf, a_size, a_list);
			return ch;
		}

		void __stdcall RenderDistribute()
		{
			NBCPP_TRY_BEGIN
			if (!g_distLoaded) {
				g_dist = Distribute::Get();
				g_distLoaded = true;
				g_groupSel = g_dist.groups.empty() ? -1 : 0;
				LoadGroupBuffers();
				SchedulePreview(0.1f);
			}
			PushStyleColor(ImGuiCol_Text, kAccent);
			TextUnformatted("Quick distribute - physics for whole groups at once");
			PopStyleColor();
			TextWrapped("Pick who (all women, named NPCs, your followers, a race ...) and for every body part a LOW END and a HIGH END preset. "
						"Each character gets a blend: by weight (CBPC's own weight slider, nothing to measure) or by the measured body (small body = low end, large = high end). "
						"Bodies come from your body mod (OBody, BodySlide ...); NBCPP only gives the physics. Nothing changes in the game until you press Distribute now.");
			if (!Config().enabled) {
				Wrapped(kYellow, "NBCPP is off (Dashboard).");
			}

			bool ch = false;
			const bool adv = UI::AdvancedOn();
			ch |= Checkbox("Quick distribute on", &g_dist.enabled);
			Tip("Off = Quick distribute does nothing (after Distribute now). Your groups stay saved.");
			if (adv) {
				SameLine();
				ch |= Checkbox("Wins over Rules", &g_dist.overRules);
			}
			Tip("On: a Quick distribute group beats a matching rule (Advanced Distribute Preset Rules tab). Off: rules win. A preset you give to one NPC (Assign NPC Preset Directly tab) always wins.");

			// ---- big buttons
			if (Button("Distribute now", ImVec2(180.0f, 0.0f))) {
				Distribute::Set(g_dist);
				Scheduler::Schedule("ui:distnow", 0.0f, []() { SetText(g_distMsg, Distribute::DistributeNow("button")); });
			}
			Tip("Makes these settings active: measures bodies (Body groups), writes the CBPC files with ONE reload and updates SMP.");
			SameLine();
			if (Button("Preview")) {
				SchedulePreview(0.0f);
			}
			Tip("Counts the loaded characters: who would get something and how many would change.");
			SameLine();
			if (Button("Remove from game")) {
				Scheduler::Schedule("ui:distclear", 0.0f, []() { SetText(g_distMsg, Distribute::Clear()); });
			}
			Tip("Takes Quick distribute out of the game (files removed, one reload). Your groups stay here.");
			if (Distribute::PendingChanges()) {
				Wrapped(kYellow, "Edited - press Distribute now to use these settings in the game.");
			} else {
				Wrapped(kGreen, "The game uses these settings.");
			}
			if (auto m = GetText(g_distMsg); !m.empty()) {
				Wrapped(kGrey, m);
			}
			TextDisabled("%s", Distribute::Status().c_str());

			{
				std::lock_guard l(g_previewLock);
				if (g_previewValid) {
					Wrapped(kAccent, std::format("Preview (loaded characters): {} of {} get Quick distribute physics, {} would change.", g_preview.get, g_preview.loaded, g_preview.change));
					if (!g_preview.perGroup.empty()) {
						std::string pg;
						for (auto& [name, n] : g_preview.perGroup) {
							pg += std::format("{}{}: {}", pg.empty() ? "" : "   ", name, n);
						}
						TextDisabled("%s", pg.c_str());
					}
					for (std::size_t e = 0; e < g_preview.examples.size() && (adv || e < 4); ++e) {
						TextDisabled("  %s", g_preview.examples[e].c_str());
					}
				}
			}

			// ---- when
			if (adv) {
				SeparatorText("When");
				TextDisabled("The button above always works. Optional:");
				KeyField("Hotkey##dist", g_dist.hotkey, ch, "DirectX scan code (0 = none). Pressing it in the game = Distribute now.");
				ch |= Checkbox("Also every", &g_dist.intervalOn);
				Tip("Off by default: the game is not changed every few seconds. On: new characters around you are included automatically.");
				SameLine();
				BeginDisabled(!g_dist.intervalOn);
				SetNextItemWidth(200.0f);
				ch |= SliderFloat("seconds##dist", &g_dist.intervalSeconds, 10.0f, 600.0f, "%.0f");
				EndDisabled();
			}  // advanced: when

			// ---- groups
			SeparatorText("Groups");
			TextDisabled("When a character is in several groups, the highest priority wins (per body part).");
			if (BeginTable("dist_groups", 6, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
				TableSetupColumn("On", ImGuiTableColumnFlags_WidthFixed, 30.0f);
				TableSetupColumn("Group");
				TableSetupColumn("Who");
				TableSetupColumn("Prio", ImGuiTableColumnFlags_WidthFixed, 40.0f);
				TableSetupColumn("Blend", ImGuiTableColumnFlags_WidthFixed, 70.0f);
				TableSetupColumn("Body parts");
				TableHeadersRow();
				for (int i = 0; i < static_cast<int>(g_dist.groups.size()); ++i) {
					auto& g = g_dist.groups[static_cast<std::size_t>(i)];
					PushID(i);
					TableNextRow();
					TableNextColumn();
					ch |= Checkbox("##on", &g.enabled);
					TableNextColumn();
					if (Selectable(g.name.c_str(), g_groupSel == i, ImGuiSelectableFlags_SpanAllColumns)) {
						g_groupSel = i;
						LoadGroupBuffers();
					}
					TableNextColumn();
					TextS(Distribute::WhoName(g.who));
					TableNextColumn();
					TextS(std::to_string(g.priority));
					TableNextColumn();
					TextS(g.blend == Distribute::kBody ? "Body" : "Weight");
					TableNextColumn();
					std::string parts;
					for (auto& [r, p] : g.regions) {
						parts += (parts.empty() ? "" : ", ") + r;
					}
					TextDisabled("%s", parts.empty() ? "(no presets yet)" : parts.c_str());
					PopID();
				}
				EndTable();
			}
			if (Button("New group")) {
				Distribute::Group g;
				g.name = std::format("Group {}", g_dist.groups.size() + 1);
				g.who = Distribute::kFemales;
				g_dist.groups.push_back(g);
				g_groupSel = static_cast<int>(g_dist.groups.size()) - 1;
				ch = true;
			}
			if (g_groupSel >= 0 && g_groupSel < static_cast<int>(g_dist.groups.size())) {
				SameLine();
				if (Button("Duplicate")) {
					auto g = g_dist.groups[static_cast<std::size_t>(g_groupSel)];
					g.name += " copy";
					g_dist.groups.push_back(g);
					g_groupSel = static_cast<int>(g_dist.groups.size()) - 1;
					ch = true;
				}
				SameLine();
				if (Button("Delete group")) {
					g_dist.groups.erase(g_dist.groups.begin() + g_groupSel);
					g_groupSel = g_dist.groups.empty() ? -1 : std::min(g_groupSel, static_cast<int>(g_dist.groups.size()) - 1);
					ch = true;
				}
			}

			if (g_groupSel >= 0 && g_groupSel < static_cast<int>(g_dist.groups.size())) {
				auto& g = g_dist.groups[static_cast<std::size_t>(g_groupSel)];
				SeparatorText(("Group: " + g.name).c_str());
				SetNextItemWidth(260.0f);
				if (InputText("Name##g", g_gName, sizeof(g_gName), ImGuiInputTextFlags_EnterReturnsTrue)) {
					g.name = g_gName;
					ch = true;
				}
				Tip("Press Enter to rename.");
				if (adv) {
					SameLine();
					SetNextItemWidth(160.0f);
					ch |= SliderInt("Priority##g", &g.priority, 0, 39);
					Tip("0..39. Higher wins when a character is in several groups.");
				}

				SetNextItemWidth(220.0f);
				if (BeginCombo("Who##g", Distribute::WhoName(g.who))) {
					for (int w = 0; w < Distribute::kWhoCount; ++w) {
						if (Selectable(Distribute::WhoName(w), w == g.who)) {
							g.who = w;
							ch = true;
						}
					}
					EndCombo();
				}
				Tip("Named NPCs = unique characters (not generic guards / bandits). Followers = whoever follows you right now.");
				if (g.who != Distribute::kPlayer) {
					SameLine();
					ch |= Checkbox("Include the player##g", &g.includePlayer);
				}
				if (adv && TreeNode("Extra filters (optional, all must match)")) {
					const char* sexes[] = { "any", "female", "male" };
					int sex = g.sex == "female" ? 1 : g.sex == "male" ? 2 : 0;
					SetNextItemWidth(120.0f);
					if (BeginCombo("Sex##g", sexes[sex])) {
						for (int i = 0; i < 3; ++i) {
							if (Selectable(sexes[i], i == sex)) {
								g.sex = i == 0 ? "" : sexes[i];
								ch = true;
							}
						}
						EndCombo();
					}
					SameLine();
					{
						static const char* futaItems[] = { "any", "futa only", "no futa" };
						SetNextItemWidth(130.0f);
						if (BeginCombo("Futa##g", futaItems[std::clamp(g.futa, 0, 2)])) {
							for (int i = 0; i < 3; ++i) {
								if (Selectable(futaItems[i], i == g.futa)) {
									g.futa = i;
									ch = true;
								}
							}
							EndCombo();
						}
						Tip(std::format("Futa = female with schlong bones, found when she loads ({} known). 'futa only' matches nobody until one is found.", Futa::Count()));
					}
					ch |= ListField("Races##g", kPickRaces, g_gRaces, sizeof(g_gRaces), g.races, "Race names (Nord) or Plugin.esp|FormID, comma separated. Any of them. Pick from the list or type.");
					ch |= ListField("Factions##g", kPickFactions, g_gFactions, sizeof(g_gFactions), g.factions, "Plugin.esp|FormID, comma separated. Member of any of them.");
					ch |= ListField("Keywords##g", kPickKeywords, g_gKeywords, sizeof(g_gKeywords), g.keywords, "Keyword editor IDs or Plugin.esp|FormID. Character or race has any of them.");
					TreePop();
				}

				SeparatorText("Blend");
				ch |= RadioButton("By weight##g", &g.blend, Distribute::kWeight);
				Tip("CBPC's weight interpolation: weight 0 = low end, weight 100 = high end. Instant, nothing measured.");
				SameLine();
				ch |= RadioButton("By measured body##g", &g.blend, Distribute::kBody);
				Tip("Measures each loaded character's body (mesh + morphs) on Distribute now: small = low end, large = high end, in steps. "
					"Characters that were not measured yet use the weight blend. Uses the Adaptive Physics to Shape tab's measuring (shape mode itself can stay off).");
				if (g.blend == Distribute::kBody && adv) {
					SameLine();
					SetNextItemWidth(160.0f);
					ch |= SliderInt("steps##g", &g.steps, 2, 20);
					Tip("How many levels between low and high end. Fewer = fewer CBPC files.");
				}

				SeparatorText("Presets per body part (low end / high end)");
				TextDisabled("Leave both on (normal) to not touch a body part. (normal) on one side = your installed values.");
				if (BeginTable("dist_regions", 3, ImGuiTableFlags_SizingStretchProp)) {
					TableSetupColumn("Body part", ImGuiTableColumnFlags_WidthFixed, 110.0f);
					TableSetupColumn("Low end");
					TableSetupColumn("High end");
					TableHeadersRow();
					for (auto& region : Config().regions) {
						PushID(region.name.c_str());
						TableNextRow();
						TableNextColumn();
						TextS(RegionLabel(region.name));
						auto it = g.regions.find(region.name);
						Distribute::RegionPair p = it != g.regions.end() ? it->second : Distribute::RegionPair{};
						bool pc = false;
						TableNextColumn();
						pc |= PresetCombo("##low", region.name, p.low, 200.0f, "(normal)");
						TableNextColumn();
						pc |= PresetCombo("##high", region.name, p.high, 200.0f, "(normal)");
						if (pc) {
							if (p.low.empty() && p.high.empty()) {
								g.regions.erase(region.name);
							} else {
								g.regions[region.name] = p;
							}
							ch = true;
						}
						PopID();
					}
					EndTable();
				}
				const auto cond = g.Conditions();
				if (adv) {
					TextDisabled("CBPC condition: %s", cond.empty() ? "(matches nobody - check Who / filters)" : cond.c_str());
				} else if (cond.empty()) {
					TextColored(kYellow, "This group matches nobody - check Who.");
				}
			}
			UI::AdvancedHint("hotkey, timer, priorities, race / faction / futa filters");
			if (ch) {
				SaveDist();
			}
			NBCPP_TRY_END("UI Quick distribute")
		}

		// ============================================================ Performance tab
		void __stdcall RenderPerformance()
		{
			NBCPP_TRY_BEGIN
			auto s = Perf::Get();
			PushStyleColor(ImGuiCol_Text, kAccent);
			TextUnformatted("Performance - from weak to strong PCs");
			PopStyleColor();
			TextWrapped("Choose a level. Custom lets you change every value below. NBCPP's work is spread over frames, SMP updates are rate limited and far away characters can have their physics switched off.");
			bool ch = false;
			bool pushShape = false;
			for (int l = 0; l < Perf::kLevelCount; ++l) {
				if (l) {
					SameLine();
				}
				if (RadioButton(Perf::LevelName(l), s.level == l)) {
					if (l == Perf::kCustom) {
						s.level = Perf::kCustom;
					} else {
						s = Perf::ForLevel(l);
						pushShape = true;
					}
					ch = true;
				}
				Tip(Perf::LevelHelp(l));
			}
			TextDisabled("%s", Perf::LevelHelp(s.level));

			const bool adv = UI::AdvancedOn();
			SeparatorText("Live");
			{
				const auto lines = Util::SplitList(Perf::StatsText(), '\n');
				for (std::size_t i = 0; i < lines.size() && (adv || i < 1); ++i) {
					TextS(lines[i]);
				}
			}
			if (adv) {
				if (Button("Reset statistics")) {
					Perf::ResetStats();
				}
				TextDisabled("Also in Self-test and Diagnose.txt.");
			}

			bool custom = false;  // any value changed by hand -> Custom
			const bool details = adv || s.level == Perf::kCustom;
			if (!details) {
				TextDisabled("Pick Custom (or tick 'Show advanced settings' on the Dashboard) to change single values.");
			}
			if (details) {
				SeparatorText("Work per frame");
				SetNextItemWidth(260.0f);
				custom |= SliderFloat("ms per frame", &s.budgetMs, 0.0f, 20.0f, s.budgetMs <= 0.0f ? "no limit" : "%.1f ms");
				Tip("How long NBCPP may work in one frame (writing files, SMP, measuring results). The rest waits for the next frame. 0 = no limit.");

				SeparatorText("SMP");
				SetNextItemWidth(260.0f);
				custom |= SliderInt("updates per second", &s.smpPerSecond, 0, 50, s.smpPerSecond <= 0 ? "no limit" : "%d");
				Tip("Characters whose SMP file NBCPP checks / swaps per second. The rest follow a moment later. 0 = no limit.");
				custom |= Checkbox("SMP only for you and your followers", &s.smpOnlyPlayerFollowers);
				SetNextItemWidth(260.0f);
				custom |= SliderFloat("SMP radius", &s.smpRadius, 0.0f, 20000.0f, s.smpRadius <= 0.0f ? "every loaded character" : "%.0f units");
				Tip("NBCPP's SMP presets only for characters within this distance. 0 = everybody who is loaded.");
				SetNextItemWidth(260.0f);
				custom |= SliderInt("max characters", &s.maxActors, 0, 100, s.maxActors <= 0 ? "no limit" : "nearest %d");
				Tip("SMP updates and body measuring of Quick distribute: only the nearest N characters (you always count). 0 = no limit.");

				SeparatorText("Distance culling");
				custom |= Checkbox("Switch physics off far away", &s.cullEnabled);
				Tip("Beyond the distance the physics of a character are stopped; NBCPP remembers its presets and switches them on again when you come closer.");
				BeginDisabled(!s.cullEnabled);
				SetNextItemWidth(260.0f);
				custom |= SliderFloat("distance", &s.cullDistance, 512.0f, 20000.0f, "%.0f units");
				Tip("70 units = 1 meter. 2048 = about 29 m.");
				SetNextItemWidth(260.0f);
				custom |= SliderFloat("margin", &s.cullHysteresis, 0.0f, 3000.0f, "%.0f units");
				Tip("Off at distance + margin, on again below the distance: no flicker when someone stands at the border.");
				custom |= Checkbox("CBPC bounce (+ its collision)", &s.cullCbpc);
				Tip("CBPC stops the bones; CBPC's collision of those bones stops with them (CBPC has no separate collision switch).");
				SameLine();
				BeginDisabled(!SMP::Available());
				custom |= Checkbox("SMP", &s.cullSmp);
				EndDisabled();
				Tip(SMP::Available() ? "FSMP TogglePhysics on the body part bones." : "Faster HDT-SMP not found.");
				custom |= Checkbox("Only characters NBCPP gives physics to", &s.cullOnlyAffected);
				SetNextItemWidth(260.0f);
				custom |= SliderFloat("check every", &s.cullCheckSeconds, 0.5f, 30.0f, "%.1f s");
				SetNextItemWidth(260.0f);
				custom |= SliderInt("max switches per check", &s.cullPerCheck, 1, 50);
				Tip("Spreads the work when many characters cross the border at once.");
				EndDisabled();
				if (auto culled = Perf::Culled(); !culled.empty()) {
					TextDisabled("Off right now:");
					for (auto& c : culled) {
						TextDisabled("  %s (%.0f units)%s%s", c.name.c_str(), c.distance, c.cbpc ? " CBPC" : "", c.smp ? " SMP" : "");
					}
				}

				SeparatorText("Pause background work");
				TextDisabled("SMP updates, measuring, automatic distribute and culling wait. Your clicks and hotkeys never wait.");
				custom |= Checkbox("while loading", &s.pauseLoading);
				SameLine();
				custom |= Checkbox("in menus", &s.pauseMenus);
				SameLine();
				custom |= Checkbox("in combat", &s.pauseCombat);

				SeparatorText("Shape mode load (set by the level)");
				SetNextItemWidth(260.0f);
				custom |= SliderFloat("measure radius", &s.shapeRadius, 200.0f, 20000.0f, "%.0f units");
				SetNextItemWidth(260.0f);
				custom |= SliderInt("measured characters", &s.shapeMaxActors, 1, 100);
				SetNextItemWidth(260.0f);
				custom |= SliderInt("steps", &s.shapeSteps, 1, 50);
				Tip("Fewer steps = fewer changes (each change refreshes that character's CBPC).");
				const char* modes[] = { "Off", "Size only", "Fit to the mesh" };
				SetNextItemWidth(260.0f);
				if (BeginCombo("adaptive collision", modes[std::clamp(s.shapeCollisionMode, 0, 2)])) {
					for (int i = 0; i < 3; ++i) {
						if (Selectable(modes[i], i == s.shapeCollisionMode)) {
							s.shapeCollisionMode = i;
							custom = true;
						}
					}
					EndCombo();
				}
				SetNextItemWidth(260.0f);
				custom |= SliderFloat("scan every", &s.shapeScanSeconds, 1.0f, 60.0f, "%.0f s");
				if (Button("Use these shape values now")) {
					pushShape = true;
					ch = true;
				}
				Tip("Writes them into the Adaptive Physics to Shape tab settings (choosing a level does this automatically).");

				SeparatorText("Memory");
				custom |= Checkbox("Forget measured body meshes after loading a save", &s.freeCacheOnLoad);
				SameLine();
				if (Button("Free memory now")) {
					Scheduler::Schedule("ui:freemem", 0.0f, []() { SetText(g_perfMsg, Perf::FreeMemory()); });
				}
				if (auto m = GetText(g_perfMsg); !m.empty()) {
					Wrapped(kGrey, m);
				}
			}  // details
			if (custom) {
				s.level = Perf::kCustom;
				ch = true;
			}
			if (ch) {
				Perf::Set(s, pushShape);
			}
			NBCPP_TRY_END("UI Performance")
		}

		// ============================================================ Backups tab
		std::vector<Backup::Entry> g_backups, g_profiles;
		Clock::time_point g_backupListTime{};
		int g_backupSel{ -1 };
		int g_profileSel{ -1 };
		bool g_selIsProfile{ false };
		Backup::Plan g_plan;
		bool g_planValid{ false };
		bool g_confirm{ false };
		char g_profileName[64]{ "My setup" };

		void RefreshBackupList(bool a_force)
		{
			if (!a_force && Clock::now() - g_backupListTime < std::chrono::seconds(3)) {
				return;
			}
			g_backupListTime = Clock::now();
			g_backups = Backup::List();
			g_profiles = Backup::Profiles();
			if (g_backupSel >= static_cast<int>(g_backups.size())) {
				g_backupSel = -1;
			}
			if (g_profileSel >= static_cast<int>(g_profiles.size())) {
				g_profileSel = -1;
			}
		}

		const Backup::Entry* SelectedEntry()
		{
			if (g_selIsProfile) {
				return g_profileSel >= 0 && g_profileSel < static_cast<int>(g_profiles.size()) ? &g_profiles[static_cast<std::size_t>(g_profileSel)] : nullptr;
			}
			return g_backupSel >= 0 && g_backupSel < static_cast<int>(g_backups.size()) ? &g_backups[static_cast<std::size_t>(g_backupSel)] : nullptr;
		}

		void ShowList(const char* a_title, const std::vector<std::string>& a_list, const ImVec4& a_color)
		{
			if (a_list.empty()) {
				return;
			}
			PushStyleColor(ImGuiCol_Text, a_color);
			if (TreeNode(std::format("{}: {}###{}", a_title, a_list.size(), a_title).c_str())) {
				for (auto& f : a_list) {
					TextS(f);
				}
				TreePop();
			}
			PopStyleColor();
		}

		void __stdcall RenderBackups()
		{
			NBCPP_TRY_BEGIN
			RefreshBackupList(false);
			auto s = Backup::Get();
			PushStyleColor(ImGuiCol_Text, kAccent);
			TextUnformatted("Backups - always a way back");
			PopStyleColor();
			TextWrapped("Copies of NBCPP's own settings (presets, rules, NPC assignments, Quick distribute, shape, performance ...) and its generated CBPC files. "
						"A restore only writes NBCPP's own settings files and makes a backup of the current state first. Identical backups are skipped.");
			TextDisabled("Where: %s", Backup::BackupDir().string().c_str());
			if (!Backup::UsesOutputFolder()) {
				Wrapped(kYellow, "No (usable) output folder: backups go to NBCPP\\Backups (MO2: Overwrite). Set an empty 'NBCPP Output' mod as output folder (SMP Editor tab) to keep them in their own mod.");
			}
			if (Button("Backup now", ImVec2(160.0f, 0.0f))) {
				SetText(g_backupMsg, Backup::BackupNow("manual"));
				g_backupListTime = {};
			}
			SameLine();
			if (Button("Refresh list")) {
				RefreshBackupList(true);
			}
			Wrapped(kGrey, Backup::LastResult());
			if (auto m = GetText(g_backupMsg); !m.empty()) {
				TextDisabled("%s", m.c_str());
			}

			bool ch = false;
			const bool adv = UI::AdvancedOn();
			if (adv && TreeNode("Automatic backups")) {
				ch |= Checkbox("Backups on", &s.enabled);
				ch |= Checkbox("after Quick distribute", &s.onDistribute);
				SameLine();
				ch |= Checkbox("after an SMP Editor bake", &s.onBake);
				SameLine();
				ch |= Checkbox("after saving settings", &s.onSettings);
				Tip("Settings, rules, presets, NPC assignments ... - bundled: one backup when nothing was saved for 30 s.");
				SetNextItemWidth(220.0f);
				ch |= SliderInt("keep newest", &s.keep, 1, 100);
				Tip("Older backups are removed (only the files listed in that backup's own manifest).");
				ch |= Checkbox("also archive the generated CBPC files", &s.includeGenerated);
				ch |= Checkbox("copy exports into the output folder (NBCPP_Exports)", &s.archiveExports);
				TreePop();
			}
			if (ch) {
				Backup::Set(s);
			}

			SeparatorText("Backups");
			if (BeginTable("backups", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0.0f, 220.0f))) {
				TableSetupColumn("When", ImGuiTableColumnFlags_WidthFixed, 150.0f);
				TableSetupColumn("Why");
				TableSetupColumn("Files", ImGuiTableColumnFlags_WidthFixed, 50.0f);
				TableSetupColumn("Version", ImGuiTableColumnFlags_WidthFixed, 60.0f);
				TableHeadersRow();
				for (int i = 0; i < static_cast<int>(g_backups.size()); ++i) {
					auto& e = g_backups[static_cast<std::size_t>(i)];
					PushID(i);
					TableNextRow();
					TableNextColumn();
					if (Selectable(e.time.empty() ? e.id.c_str() : e.time.c_str(), !g_selIsProfile && g_backupSel == i, ImGuiSelectableFlags_SpanAllColumns)) {
						g_backupSel = i;
						g_selIsProfile = false;
						g_planValid = false;
						g_confirm = false;
					}
					TableNextColumn();
					TextS(e.reason);
					TableNextColumn();
					TextS(std::to_string(e.files));
					TableNextColumn();
					TextS(e.version);
					PopID();
				}
				EndTable();
			}
			if (g_backups.empty()) {
				TextDisabled("No backups yet.");
			}

			if (adv) {
				SeparatorText("Settings profiles (export / import)");
				TextDisabled("A profile = your settings only (no generated files). Share it or switch between setups. Where: %s", Backup::ProfileDir().string().c_str());
				SetNextItemWidth(220.0f);
				InputText("##profilename", g_profileName, sizeof(g_profileName));
				SameLine();
				if (Button("Export profile")) {
					SetText(g_backupMsg, Backup::ExportProfile(g_profileName));
					RefreshBackupList(true);
				}
				for (int i = 0; i < static_cast<int>(g_profiles.size()); ++i) {
					auto& e = g_profiles[static_cast<std::size_t>(i)];
					PushID(1000 + i);
					if (Selectable(std::format("{}  ({}, {} files)", e.id, e.time, e.files).c_str(), g_selIsProfile && g_profileSel == i)) {
						g_profileSel = i;
						g_selIsProfile = true;
						g_planValid = false;
						g_confirm = false;
					}
					PopID();
				}
			} else {
				UI::AdvancedHint("automatic backup options, settings profiles");
			}

			if (auto* sel = SelectedEntry()) {
				SeparatorText(std::format("{} {}", sel->kind == "profile" ? "Profile" : "Backup", sel->id).c_str());
				if (Button("Preview restore")) {
					g_plan = Backup::PlanRestore(*sel);
					g_planValid = true;
					g_confirm = false;
				}
				Tip("Shows what a restore would change. Nothing is written.");
				if (sel->kind == "profile") {
					SameLine();
					if (Button("Delete profile")) {
						SetText(g_backupMsg, Backup::DeleteProfile(*sel));
						g_profileSel = -1;
						g_planValid = false;
						RefreshBackupList(true);
					}
				}
				if (g_planValid) {
					if (!g_plan.error.empty()) {
						Wrapped(kRed, g_plan.error);
					} else {
						TextS(std::format("{} new, {} changed, {} the same, {} newer files kept, {} blocked", g_plan.added.size(), g_plan.changed.size(), g_plan.same.size(), g_plan.kept.size(),
							g_plan.blocked.size()));
						ShowList("Will be added", g_plan.added, kGreen);
						ShowList("Will be replaced", g_plan.changed, kYellow);
						ShowList("Newer than the backup - kept as they are", g_plan.kept, kGrey);
						ShowList("Blocked (no NBCPP marker - never overwritten)", g_plan.blocked, kRed);
						TextDisabled("Generated CBPC files are rebuilt from the restored settings.");
						Checkbox("I want to restore this", &g_confirm);
						SameLine();
						BeginDisabled(!g_confirm || (g_plan.added.empty() && g_plan.changed.empty()));
						if (Button("Restore")) {
							const auto entry = *sel;
							g_confirm = false;
							g_planValid = false;
							Scheduler::Schedule("ui:restore", 0.0f, [entry]() {
								SetText(g_backupMsg, Backup::Restore(entry));
								g_distLoaded = false;  // the Simple Distribute Presets tab reloads its settings
							});
						}
						EndDisabled();
					}
				}
			}
			NBCPP_TRY_END("UI Backups")
		}
	}

	// ============================================================ public helpers

	bool ListPicker(const char* a_id, int a_kind, char* a_buf, std::size_t a_size, std::vector<std::string>& a_list)
	{
		if (a_kind < 0 || a_kind >= kPickCount) {
			return false;
		}
		bool changed = false;
		PushID(a_id);
		SetNextItemWidth(40.0f);
		if (BeginCombo("##pick", "+", ImGuiComboFlags_HeightLarge)) {
			RequestPicks(a_kind);
			auto& filter = g_pickFilter[a_id];
			if (IsWindowAppearing()) {
				SetKeyboardFocusHere();
			}
			SetNextItemWidth(320.0f);
			InputTextWithHint("##filter", "type to filter ...", filter.data(), filter.size());
			const std::string f = Util::Lower(Util::Trim(filter.data()));
			std::vector<PickItem> items;
			bool ready = false;
			{
				std::lock_guard l(g_pickLock);
				ready = g_pickReady[static_cast<std::size_t>(a_kind)];
				items = g_pickItems[static_cast<std::size_t>(a_kind)];
			}
			if (!ready) {
				TextDisabled("loading ...");
			} else if (items.empty()) {
				TextDisabled(a_kind == kPickNpcs || a_kind == kPickBases ? "nobody loaded nearby" : "nothing found");
			}
			int shown = 0;
			for (auto& it : items) {
				if (!f.empty() && Util::Lower(it.label).find(f) == std::string::npos) {
					continue;
				}
				if (++shown > 300) {
					TextDisabled("... more - type to filter");
					break;
				}
				const bool has = std::find(a_list.begin(), a_list.end(), it.value) != a_list.end();
				if (Selectable(it.label.c_str(), has)) {
					if (!has) {
						a_list.push_back(it.value);
					} else {
						std::erase(a_list, it.value);
					}
					std::snprintf(a_buf, a_size, "%s", JoinList(a_list).c_str());
					changed = true;
				}
			}
			EndCombo();
		}
		Tip("Pick from what is in your game (click again to remove). You can still type in the field.");
		PopID();
		return changed;
	}

	void RenderNotificationsSection()
	{
		NBCPP_TRY_BEGIN
		if (!CollapsingHeader("Notifications (top left of the screen)")) {
			return;
		}
		auto s = Notify::Get();
		bool ch = false;
		TextWrapped("Short messages like \"NBCPP: Aela - Breasts: Firm_Big (rule Followers)\". Off by default. Every type has its own switch; many messages at once are bundled (\"+6 more\").");
		ch |= Checkbox("Notifications on", &s.enabled);
		SameLine();
		ch |= Checkbox("log only (nothing on screen)", &s.logOnly);
		Tip("Writes them to NBCPP.log (and the list below) only.");
		TextUnformatted("About:");
		SameLine();
		ch |= RadioButton("you", &s.audience, Notify::kPlayer);
		SameLine();
		ch |= RadioButton("you + followers", &s.audience, Notify::kPlayerFollowers);
		SameLine();
		ch |= RadioButton("everybody", &s.audience, Notify::kEveryone);
		if (BeginTable("notifytypes", 2, ImGuiTableFlags_SizingStretchSame)) {
			for (int i = 0; i < static_cast<int>(Notify::Type::kCount); ++i) {
				TableNextColumn();
				bool v = s.types[static_cast<std::size_t>(i)];
				if (Checkbox(Notify::TypeName(static_cast<Notify::Type>(i)), &v)) {
					s.types[static_cast<std::size_t>(i)] = v;
					ch = true;
				}
				Tip(Notify::TypeHelp(static_cast<Notify::Type>(i)));
			}
			EndTable();
		}
		ch |= Checkbox("show where a preset comes from", &s.showSource);
		Tip("\"(rule X)\", \"(NPC assignment)\", \"(Quick distribute 'Women')\"");
		SetNextItemWidth(200.0f);
		ch |= SliderInt("messages per window", &s.maxPerWindow, 1, 20);
		SameLine();
		SetNextItemWidth(160.0f);
		ch |= SliderFloat("window", &s.windowSeconds, 1.0f, 60.0f, "%.0f s");
		Tip("At most this many messages per window; the rest becomes one '+N more' line.");
		SetNextItemWidth(200.0f);
		ch |= SliderFloat("report presets after loading", &s.presetDelay, 0.5f, 30.0f, "%.1f s");
		if (ch) {
			Notify::Set(s);
		}
		if (Button("Test: report my presets")) {
			Scheduler::Schedule("ui:notifytest", 0.0f, []() {
				auto pc = RE::PlayerCharacter::GetSingleton();
				if (!Notify::Wants(Notify::Type::Preset, pc)) {
					SetText(g_notifyMsg, "Switch on notifications and the 'Preset applied' type first.");
					return;
				}
				Notify::ReportPresets(pc, "test");
				SetText(g_notifyMsg, Distribute::EffectiveFor(pc).empty() ? "You have no NBCPP presets right now - nothing to report." : "Sent (close the menu to see it).");
			});
		}
		if (auto m = GetText(g_notifyMsg); !m.empty()) {
			SameLine();
			TextDisabled("%s", m.c_str());
		}
		TextDisabled("%s", Notify::Status().c_str());
		auto recent = Notify::Recent();
		if (!recent.empty() && TreeNode("Last messages")) {
			for (auto it = recent.rbegin(); it != recent.rend(); ++it) {
				TextS(*it);
			}
			TreePop();
		}
		NBCPP_TRY_END("UI Notifications")
	}

	void RegisterQuickDistribute()
	{
		AddPage("distribute", RenderDistribute);
	}

	void RegisterPerformanceBackups()
	{
		AddPage("performance", RenderPerformance);
		AddPage("backups", RenderBackups);
	}
}
