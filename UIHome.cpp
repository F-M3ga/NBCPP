// 1.8: the new menu (top bar with New/Classic, Simple/Advanced, Standard 9/All shipped), "Quick Setup",
// "Other Physics Mods", "Live Preview Panel" and the live panel itself: a SKSE Menu Framework window that does NOT
// pause the game, so you see the physics change while you pick presets, tune and play an animation on the NPC.
#include "UI.h"
#include "Apply.h"
#include "Config.h"
#include "Data.h"
#include "Distribute.h"
#include "Game.h"
#include "Log.h"
#include "Papyrus.h"
#include "Presets.h"
#include "Util.h"
#include "Yield.h"

#include "SKSEMenuFramework.h"

namespace NBCPP::UI
{
	namespace
	{
		using namespace ImGuiMCP;

		const ImVec4 kYellow{ 1.0f, 0.8f, 0.2f, 1.0f };
		const ImVec4 kRed{ 1.0f, 0.4f, 0.4f, 1.0f };
		const ImVec4 kGreen{ 0.45f, 1.0f, 0.45f, 1.0f };
		const ImVec4 kGrey{ 0.6f, 0.6f, 0.6f, 1.0f };
		const ImVec4 kAccent{ 0.55f, 0.75f, 1.0f, 1.0f };
		const ImVec4 kSegOn{ 0.17f, 0.35f, 0.60f, 1.0f };
		const ImVec4 kSegOff{ 0.16f, 0.18f, 0.21f, 1.0f };
		const ImVec4 kGo{ 0.17f, 0.48f, 0.29f, 1.0f };

		constexpr const char* kQuickGroup = "Quick setup";

		void Tip(const std::string& text)
		{
			if (!text.empty() && IsItemHovered()) {
				SetTooltip("%s", text.c_str());
			}
		}

		void TextS(const std::string& s) { TextUnformatted(s.c_str()); }

		void Wrapped(const ImVec4& c, const std::string& s)
		{
			PushStyleColor(ImGuiCol_Text, c);
			TextWrapped("%s", s.c_str());
			PopStyleColor();
		}

		void Title(const char* a_text)
		{
			PushStyleColor(ImGuiCol_Text, kAccent);
			TextUnformatted(a_text);
			PopStyleColor();
		}

		// segmented button: highlighted when active, returns true when clicked
		bool Seg(const char* a_label, bool a_active)
		{
			PushStyleColor(ImGuiCol_Button, a_active ? kSegOn : kSegOff);
			const bool clicked = Button(a_label);
			PopStyleColor();
			return clicked && !a_active;
		}

		bool GoButton(const char* a_label, ImVec2 a_size = ImVec2(0.0f, 0.0f))
		{
			PushStyleColor(ImGuiCol_Button, kGo);
			const bool clicked = Button(a_label, a_size);
			PopStyleColor();
			return clicked;
		}

		// text written by main thread jobs, read by the menu
		std::mutex g_textLock;
		std::string g_quickMsg, g_liveMsg, g_otherMsg;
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

		void SaveSettings()
		{
			std::string msg;
			SaveUserSettings(msg);
		}

		// ------------------------------------------------------------ preset lists (Standard 9 / All shipped)
		struct PresetLists
		{
			std::vector<std::string> recommended;  // first 3 of the standard list
			std::vector<std::string> more;         // rest of the standard list
			std::vector<std::string> shipped;      // every other shipped preset (All shipped)
			std::vector<std::string> mine;         // user presets that are not shipped
		};

		PresetLists ListsFor(const std::string& a_region)
		{
			PresetLists out;
			auto& store = Store::Get();
			std::lock_guard g(store.lock);
			auto& lib = PresetLibrary::Get();
			const auto all = lib.Names(a_region);
			std::vector<std::string> shippedNames;
			std::set<std::string> shippedSet;
			if (auto it = lib.shipped.find(a_region); it != lib.shipped.end()) {
				for (auto& [n, _] : it->second) {
					shippedNames.push_back(n);
					shippedSet.insert(n);
				}
			}
			for (auto& n : all) {
				if (!shippedSet.count(n)) {
					out.mine.push_back(n);
				}
			}
			const auto standard = Config().StandardFor(a_region, shippedNames.empty() ? all : shippedNames);
			for (std::size_t i = 0; i < standard.size(); ++i) {
				(i < 3 ? out.recommended : out.more).push_back(standard[i]);
			}
			for (auto& n : shippedNames) {
				if (std::find(standard.begin(), standard.end(), n) == standard.end()) {
					out.shipped.push_back(n);
				}
			}
			return out;
		}

		std::string DescriptionOf(const std::string& a_region, const std::string& a_name)
		{
			auto& store = Store::Get();
			std::lock_guard g(store.lock);
			auto p = PresetLibrary::Get().Find(a_region, a_name);
			return p ? p->description : std::string{};
		}

		// list of presets as Selectables; returns the clicked name
		std::optional<std::string> PresetPicker(const std::string& a_region, const std::string& a_current, const char* a_id)
		{
			std::optional<std::string> picked;
			const auto lists = ListsFor(a_region);
			auto row = [&](const std::string& n, const char* a_tag) {
				auto label = std::format("{}{}##{}{}", n, a_tag, a_id, n);
				if (Selectable(label.c_str(), Util::IEquals(n, a_current))) {
					picked = n;
				}
				Tip(DescriptionOf(a_region, n));
			};
			TextDisabled("Recommended");
			for (auto& n : lists.recommended) {
				row(n, "");
			}
			if (!lists.more.empty()) {
				auto head = std::format("More standard ({})##more{}", lists.more.size(), a_id);
				if (TreeNode(head.c_str())) {
					for (auto& n : lists.more) {
						row(n, "");
					}
					TreePop();
				}
			}
			if (Config().allShipped && !lists.shipped.empty()) {
				auto head = std::format("All shipped ({})##all{}", lists.shipped.size(), a_id);
				if (TreeNode(head.c_str())) {
					for (auto& n : lists.shipped) {
						row(n, "");
					}
					TreePop();
				}
			}
			if (!lists.mine.empty()) {
				auto head = std::format("My presets ({})##mine{}", lists.mine.size(), a_id);
				if (TreeNode(head.c_str())) {
					for (auto& n : lists.mine) {
						row(n, "  (yours)");
					}
					TreePop();
				}
			}
			return picked;
		}

		// combo version (Quick setup per body part)
		bool PresetComboStd(const char* a_label, const std::string& a_region, std::string& a_value)
		{
			bool ch = false;
			const auto lists = ListsFor(a_region);
			SetNextItemWidth(240.0f);
			if (BeginCombo(a_label, a_value.empty() ? "(your normal physics)" : a_value.c_str())) {
				if (Selectable("(your normal physics)", a_value.empty())) {
					a_value.clear();
					ch = true;
				}
				auto add = [&](const std::vector<std::string>& v, const char* head) {
					if (v.empty()) {
						return;
					}
					SeparatorText(head);
					for (auto& n : v) {
						if (Selectable(n.c_str(), Util::IEquals(n, a_value))) {
							a_value = n;
							ch = true;
						}
					}
				};
				add(lists.recommended, "Recommended");
				add(lists.more, "Standard");
				if (Config().allShipped) {
					add(lists.shipped, "All shipped");
				}
				add(lists.mine, "My presets");
				EndCombo();
			}
			return ch;
		}

		// ------------------------------------------------------------ menu layout (new / classic)
		struct NewItem
		{
			const char* id;
			const char* path;  // folder/title under NBCPP
			bool advanced;
		};
		const NewItem kNewLayout[] = {
			{ "quick", "Start/Quick Setup", false },
			{ "npcs", "Start/People (one NPC)", false },
			{ "live", "Start/Live Preview Panel", false },
			{ "dashboard", "Start/Overview", false },
			{ "distribute", "Groups/Distribute to Groups", false },
			{ "rules", "Groups/Rules", true },
			{ "presets", "Fine-tune/Presets", true },
			{ "shape", "Fine-tune/Body Shape", true },
			{ "lab", "Fine-tune/SMP Editor", true },
			{ "reset", "Fix Problems/Reset Physics", false },
			{ "troubleshoot", "Fix Problems/Troubleshoot", false },
			{ "selftest", "Fix Problems/Self Tests", true },
			{ "inspect", "Fix Problems/Who Moves What", true },
			{ "othermods", "More/Other Physics Mods", false },
			{ "gt", "More/Softbody and OStim", true },
			{ "performance", "More/Performance", false },
			{ "backups", "More/Backups", false },
			{ "settings", "More/Settings", false },
			{ "help", "More/Help", false },
		};
		const char* kFolders[] = { "Start", "Groups", "Fine-tune", "Fix Problems", "More" };

		bool g_layoutBoth{ false };                    // both menus registered (SetSectionFlags available)
		std::vector<std::string> g_classicTitles;      // titles of the classic (flat) items

		bool FlagsApiAvailable()
		{
			return SKSEMenuFramework::Model::Internal::GetFunction<SKSEMenuFramework::Model::SetSectionFlagsFunction>("SetSectionFlags") != nullptr;
		}

		void SetHidden(const std::string& a_path, bool a_hidden)
		{
			SKSEMenuFramework::SetSectionFlags("NBCPP/" + a_path, a_hidden ? SKSEMenuFramework::SectionFlags_Hidden : SKSEMenuFramework::SectionFlags_None,
				SKSEMenuFramework::SectionFlags_Hidden);
		}
	}

	// ============================================================ shared: top bar
	void TopBar()
	{
		auto& cfg = Config();
		bool ch = false;
		if (g_layoutBoth) {
			TextDisabled("Menu");
			SameLine();
			if (Seg("New##ms", cfg.newMenu)) {
				cfg.newMenu = true;
				ch = true;
			}
			SameLine(0.0f, 0.0f);
			if (Seg("Classic##ms", !cfg.newMenu)) {
				cfg.newMenu = false;
				ch = true;
			}
			Tip("New: pages grouped by what you want to do. Classic: the old tab list. Both have every feature.");
			SameLine(0.0f, 18.0f);
		}
		TextDisabled("View");
		SameLine();
		if (Seg("Simple##vw", !cfg.showAdvanced)) {
			cfg.showAdvanced = false;
			ch = true;
		}
		SameLine(0.0f, 0.0f);
		if (Seg("Advanced##vw", cfg.showAdvanced)) {
			cfg.showAdvanced = true;
			ch = true;
		}
		Tip("Simple: only what most people need. Advanced: every setting and page. Nothing changes in the game.");
		SameLine(0.0f, 18.0f);
		TextDisabled("Preset lists");
		SameLine();
		if (Seg("Standard 9##pl", !cfg.allShipped)) {
			cfg.allShipped = false;
			ch = true;
		}
		SameLine(0.0f, 0.0f);
		if (Seg("All shipped##pl", cfg.allShipped)) {
			cfg.allShipped = true;
			ch = true;
		}
		Tip("Standard 9: max 9 presets per body part (3 recommended on top). All shipped: every preset NBCPP ships. Your own presets are always listed.");
		SameLine(0.0f, 18.0f);
		if (GoButton(LivePanelOpen() ? "Live preview panel (open)" : "> Live preview panel")) {
			OpenLivePanel(true);
		}
		Tip("A small window that stays open while the game runs: pick presets, tune and play an animation on an NPC and watch the physics change.");
		if (ch) {
			SaveSettings();
			UpdateMenuLayout();
		}
		Separator();
	}

	void UpdateMenuLayout()
	{
		if (!g_layoutBoth) {
			return;
		}
		const auto& cfg = Config();
		for (auto& t : g_classicTitles) {
			SetHidden(t, cfg.newMenu);
		}
		std::map<std::string, bool> folderVisible;
		for (auto& it : kNewLayout) {
			const bool hidden = !cfg.newMenu || (it.advanced && !cfg.showAdvanced);
			SetHidden(it.path, hidden);
			const std::string path = it.path;
			folderVisible[path.substr(0, path.find('/'))] |= !hidden;
		}
		for (auto* f : kFolders) {
			SetHidden(f, !folderVisible[f]);
		}
	}

	// ============================================================ Quick setup
	namespace
	{
		struct QuickState
		{
			bool loaded{ false };
			int who{ Distribute::kFemales };
			std::string look;                                // selected look ("" = custom)
			bool bigger{ false };
			int steps{ 5 };
			std::map<std::string, Distribute::RegionPair> parts;  // region -> small / large
			bool exists{ false };
			bool enabled{ true };
		} g_qs;

		const Settings::Look* FindLook(const std::string& a_name)
		{
			for (auto& l : Config().looks) {
				if (Util::IEquals(l.name, a_name)) {
					return &l;
				}
			}
			return nullptr;
		}

		void LoadQuick()
		{
			g_qs = {};
			g_qs.loaded = true;
			const auto set = Distribute::Get();
			for (auto& gr : set.groups) {
				if (!Util::IEquals(gr.name, kQuickGroup)) {
					continue;
				}
				g_qs.exists = true;
				g_qs.enabled = gr.enabled;
				g_qs.who = gr.who;
				g_qs.bigger = gr.blend == Distribute::kBody;
				g_qs.steps = gr.steps;
				g_qs.parts = gr.regions;
			}
			// which look is it?
			for (auto& l : Config().looks) {
				bool same = !l.parts.empty();
				for (auto& [region, pair] : l.parts) {
					auto it = g_qs.parts.find(region);
					same &= it != g_qs.parts.end() && Util::IEquals(it->second.low, pair.first);
				}
				if (same && l.parts.size() == g_qs.parts.size()) {
					g_qs.look = l.name;
					break;
				}
			}
		}

		void PickLook(const Settings::Look& a_look)
		{
			g_qs.look = a_look.name;
			g_qs.parts.clear();
			for (auto& [region, pair] : a_look.parts) {
				g_qs.parts[region] = { pair.first, pair.second };
			}
		}

		std::string LookSummary(const Settings::Look& a_look)
		{
			std::string s;
			for (auto& [region, pair] : a_look.parts) {
				s += (s.empty() ? "" : ", ") + RegionLabel(region) + " " + pair.first + (Util::IEquals(pair.first, pair.second) ? "" : " > " + pair.second);
			}
			return s;
		}

		// writes the "Quick setup" group into the Quick distribute settings and distributes
		void ApplyQuick(bool a_remove)
		{
			auto set = Distribute::Get();
			auto it = std::find_if(set.groups.begin(), set.groups.end(), [](const Distribute::Group& g) { return Util::IEquals(g.name, kQuickGroup); });
			if (a_remove) {
				if (it != set.groups.end()) {
					set.groups.erase(it);
				}
			} else {
				if (it == set.groups.end()) {
					Distribute::Group g;
					g.name = kQuickGroup;
					g.priority = 0;  // your own groups win over it
					set.groups.insert(set.groups.begin(), g);
					it = set.groups.begin();
				}
				it->enabled = true;
				it->who = g_qs.who;
				it->blend = g_qs.bigger ? Distribute::kBody : Distribute::kWeight;
				it->steps = std::clamp(g_qs.steps, 2, 20);
				it->regions.clear();
				for (auto& [region, pair] : g_qs.parts) {
					if (pair.low.empty() && pair.high.empty()) {
						continue;
					}
					Distribute::RegionPair p = pair;
					if (!g_qs.bigger || p.high.empty()) {
						p.high = p.low;  // same preset for everyone (no body size difference)
					}
					it->regions[region] = p;
				}
				set.enabled = true;
			}
			Distribute::Set(set);
			Scheduler::Schedule("ui:quick", 0.0f, [a_remove]() {
				SetText(g_quickMsg, (a_remove ? "Quick setup removed. " : "Quick setup applied. ") + Distribute::DistributeNow("Quick setup"));
			});
			g_qs.exists = !a_remove;
		}

		void __stdcall RenderQuick()
		{
			NBCPP_TRY_BEGIN
			if (!g_qs.loaded) {
				LoadQuick();
			}
			auto& cfg = Config();
			Title("Quick setup - three steps, then Apply");
			TopBar();
			if (!cfg.enabled) {
				Wrapped(kYellow, "NBCPP is off (Start > Overview). Turn it on first.");
			}

			SeparatorText("1. Other physics mods");
			if (Checkbox("Step aside where another physics mod takes over", &cfg.yieldOn)) {
				SaveSettings();
				Yield::Reload();
				Apply::Request(0.2f);
			}
			Tip("When another physics mod says it handles a body part (a file in NBCPP\\Yield or an SKSE message), NBCPP writes nothing for that part. Details: More > Other Physics Mods.");
			TextDisabled("%s", Yield::Status().c_str());

			SeparatorText("2. A look for everyone");
			const char* whoNames[] = { "Women", "Everyone", "Named NPCs", "Followers" };
			const int whoIds[] = { Distribute::kFemales, Distribute::kEveryone, Distribute::kNamed, Distribute::kFollowers };
			int whoIdx = 0;
			for (int i = 0; i < 4; ++i) {
				if (whoIds[i] == g_qs.who) {
					whoIdx = i;
				}
			}
			SetNextItemWidth(200.0f);
			if (Combo("Who", &whoIdx, whoNames, 4)) {
				g_qs.who = whoIds[whoIdx];
			}
			Tip("A preset you give to one NPC (People) always wins. Your own groups (Distribute to Groups) win over Quick setup.");
			const auto& looks = cfg.looks;
			if (looks.empty()) {
				TextDisabled("No looks defined ([Looks] in NBCPP.ini). Pick per body part below.");
			}
			auto lookRow = [&](const Settings::Look& l) {
				const bool sel = Util::IEquals(g_qs.look, l.name);
				if (RadioButton(l.name.c_str(), sel)) {
					PickLook(l);
				}
				SameLine();
				TextDisabled("%s", LookSummary(l).c_str());
			};
			for (std::size_t i = 0; i < looks.size() && i < 3; ++i) {
				lookRow(looks[i]);
			}
			if (looks.size() > 3) {
				auto head = std::format("More looks ({})", looks.size() - 3);
				if (TreeNode(head.c_str())) {
					for (std::size_t i = 3; i < looks.size(); ++i) {
						lookRow(looks[i]);
					}
					TreePop();
				}
			}
			if (TreeNode("Change one body part")) {
				for (auto& region : cfg.regions) {
					if (region.cbpcAliases.empty() && region.cbpcKeywords.empty()) {
						continue;  // collision only (Hands)
					}
					PushID(region.name.c_str());
					auto& pair = g_qs.parts[region.name];
					auto label = RegionLabel(region.name);
					if (PresetComboStd(label.c_str(), region.name, pair.low)) {
						g_qs.look.clear();
					}
					if (g_qs.bigger) {
						SameLine();
						if (PresetComboStd("large bodies", region.name, pair.high)) {
							g_qs.look.clear();
						}
					}
					PopID();
				}
				TreePop();
			}

			SeparatorText("3. Bigger bodies, more physics");
			Checkbox("Characters with bigger proportions get more physics", &g_qs.bigger);
			Tip("NBCPP measures each body (the mesh it really wears, RaceMenu morphs, weight): small bodies get the first preset, large bodies the second (after '>' in the look), in steps.");
			if (g_qs.bigger) {
				SetNextItemWidth(200.0f);
				SliderInt("Steps between small and large", &g_qs.steps, 2, 20);
				Tip("More steps = smoother difference between bodies. Each step is one CBPC profile.");
			}

			Spacing();
			if (GoButton("Apply", ImVec2(160.0f, 0.0f))) {
				ApplyQuick(false);
			}
			Tip("Writes the 'Quick setup' group (Distribute to Groups) and distributes once. Nothing changes every few seconds.");
			SameLine();
			if (g_qs.exists && Button("Remove Quick setup")) {
				ApplyQuick(true);
			}
			SameLine();
			if (Button("Reload")) {
				LoadQuick();
			}
			auto msg = GetText(g_quickMsg);
			if (!msg.empty()) {
				TextWrapped("%s", msg.c_str());
			}
			Spacing();
			TextDisabled("Fine-tune one NPC while you watch: open the Live preview panel (button above).");
			NBCPP_TRY_END("UI Quick setup")
		}
	}

	// ============================================================ Other physics mods
	namespace
	{
		char g_ymod[64]{};
		char g_ydll[96]{};
		std::map<std::string, bool> g_yparts;

		std::string WriteYieldFile()
		{
			const std::string mod = Util::Trim(g_ymod);
			if (mod.empty()) {
				return "Type the name of the other mod first.";
			}
			std::string regions;
			for (auto& [r, on] : g_yparts) {
				if (on) {
					regions += (regions.empty() ? "" : ", ") + r;
				}
			}
			if (regions.empty()) {
				return "Tick at least one body part.";
			}
			const auto path = kRootDir / "Yield" / (Util::SafeName(mod) + ".ini");
			if (!Util::IsOursOrMissing(path, kUserMarker)) {
				return "That file exists and was not made by NBCPP - not overwritten.";
			}
			std::ostringstream out;
			out << "; " << kUserMarker << " - NBCPP steps aside for these body parts (menu: Other Physics Mods)\n";
			out << "[Yield]\nMod = " << mod << "\nRegions = " << regions << "\n";
			const std::string dll = Util::Trim(g_ydll);
			if (!dll.empty()) {
				out << "; only while this dll is loaded\nWhenDll = " << dll << "\n";
			}
			out << "Enabled = true\n";
			std::error_code ec;
			std::filesystem::create_directories(path.parent_path(), ec);
			std::string err;
			if (!Util::WriteTextAtomic(path, out.str(), err)) {
				return "Could not write: " + err;
			}
			Yield::Reload();
			return "Saved " + path.filename().string() + ". NBCPP now steps aside for: " + regions + ".";
		}

		void __stdcall RenderOtherMods()
		{
			NBCPP_TRY_BEGIN
			auto& cfg = Config();
			Title("Other physics mods - NBCPP steps aside where they work");
			TopBar();
			TextWrapped("Another physics mod (a skin/softbody mod, a future physics mod ...) can take over body parts. "
						"NBCPP then writes nothing for those parts: no CBPC, collision or SMP values, and shape mode leaves them alone. "
						"Nothing of the other mod is changed, and NBCPP keeps working on every other body part.");
			if (Checkbox("Step aside for other physics mods", &cfg.yieldOn)) {
				SaveSettings();
				Yield::Reload();
				Apply::Request(0.2f);
			}
			TextDisabled("%s", Yield::Status().c_str());

			SeparatorText("Registered");
			const auto claims = Yield::Claims();
			if (claims.empty()) {
				TextDisabled("Nothing registered. Add one below, or a mod can register itself.");
			} else if (BeginTable("claims", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
				TableSetupColumn("Mod");
				TableSetupColumn("Body parts");
				TableSetupColumn("From");
				TableSetupColumn("Active");
				TableHeadersRow();
				for (auto& c : claims) {
					TableNextColumn();
					TextS(c.mod);
					TableNextColumn();
					std::string r;
					for (auto& x : c.regions) {
						r += (r.empty() ? "" : ", ") + x;
					}
					TextS(r);
					TableNextColumn();
					TextS(c.source);
					TableNextColumn();
					if (c.active) {
						TextColored(kGreen, "yes");
					} else {
						TextColored(kGrey, "no (%s)", c.note.c_str());
					}
				}
				EndTable();
			}
			if (Button("Read the files again")) {
				Yield::Reload();
				SetText(g_otherMsg, "Read again. " + Yield::Status());
			}

			SeparatorText("Add a mod yourself");
			SetNextItemWidth(260.0f);
			InputText("Mod name", g_ymod, sizeof(g_ymod));
			SetNextItemWidth(260.0f);
			InputText("Only while this dll is loaded (optional)", g_ydll, sizeof(g_ydll));
			Tip("For example the mod's SKSE plugin file name. Empty = always.");
			for (auto& region : cfg.regions) {
				bool& on = g_yparts[region.name];
				Checkbox(RegionLabel(region.name).c_str(), &on);
				SameLine();
			}
			NewLine();
			if (Button("Save")) {
				SetText(g_otherMsg, WriteYieldFile());
			}
			auto msg = GetText(g_otherMsg);
			if (!msg.empty()) {
				TextWrapped("%s", msg.c_str());
			}

			if (UI::AdvancedOn() && CollapsingHeader("For mod authors")) {
				TextWrapped("Any SKSE plugin can ask NBCPP to step aside, no dependency needed:");
				BulletText("SKSE message to \"NBCPP\": type 0x4E424359 ('NBCY') = take over, data = \"Breasts,Butt\" (zero terminated; \"all\" = every part)");
				BulletText("type 0x4E424352 ('NBCR') = give the body parts back to NBCPP");
				BulletText("or ship Data\\SKSE\\Plugins\\NBCPP\\Yield\\<YourMod>.ini:  [Yield]  Mod = ...  Regions = ...  WhenDll = ...  WhenPlugin = ...");
				TextWrapped("Send the message at or after kDataLoaded. NBCPP re-applies once; the player can switch stepping aside off.");
			}
			NBCPP_TRY_END("UI Other physics mods")
		}
	}

	// ============================================================ Live preview panel
	namespace
	{
		SKSEMenuFramework::Model::WindowInterface* g_liveWin{ nullptr };
		std::atomic<bool> g_mouse{ false };

		// target
		Game::ActorInfo g_lt;
		bool g_ltHas{ false };
		int g_ltPending{ 0 };  // 1 player, 2 console / in front
		std::uint64_t g_ltGen{ 0 };
		std::string g_lregion{ "Breasts" };
		bool g_lAllSliders{ false };
		bool g_lAuto{ true };
		char g_lSaveName[48]{};

		// effective presets of the target (main thread job)
		std::mutex g_effLock;
		std::map<std::string, Distribute::Effective> g_eff;
		std::string g_effKey;

		void RefreshEffective()
		{
			const auto key = g_lt.key;
			Scheduler::Schedule("live:eff", 0.3f, [key]() {
				std::map<std::string, Distribute::Effective> eff;
				if (auto a = Game::FindActor(key)) {
					eff = Distribute::EffectiveFor(a);
				}
				std::lock_guard l(g_effLock);
				g_eff = std::move(eff);
				g_effKey = key;
			});
		}

		// undo: snapshots of the target's NPC entry
		struct Snap
		{
			std::string key;
			std::optional<ManagedNpc> npc;
		};
		std::vector<Snap> g_undo;
		std::map<std::string, std::optional<ManagedNpc>> g_firstSnap;  // key -> before the panel touched it

		void Snapshot()
		{
			auto& store = Store::Get();
			std::lock_guard g(store.lock);
			std::optional<ManagedNpc> cur;
			if (auto it = store.npcs.find(g_lt.key); it != store.npcs.end()) {
				cur = it->second;
			}
			g_undo.push_back({ g_lt.key, cur });
			if (g_undo.size() > 30) {
				g_undo.erase(g_undo.begin());
			}
			if (!g_firstSnap.count(g_lt.key)) {
				g_firstSnap[g_lt.key] = cur;
			}
		}

		void Restore(const std::string& a_key, const std::optional<ManagedNpc>& a_npc)
		{
			auto& store = Store::Get();
			std::lock_guard g(store.lock);
			if (a_npc) {
				store.npcs[a_key] = *a_npc;
			} else {
				store.npcs.erase(a_key);
			}
			store.dirty = true;
		}

		void ApplySoon(float a_delay)
		{
			Apply::Request(a_delay);
			RefreshEffective();
		}

		std::string AssignedPreset(const std::string& a_region)
		{
			auto& store = Store::Get();
			std::lock_guard g(store.lock);
			if (auto it = store.npcs.find(g_lt.key); it != store.npcs.end()) {
				if (auto r = it->second.regions.find(a_region); r != it->second.regions.end()) {
					return r->second;
				}
			}
			return {};
		}

		std::string EffectivePreset(const std::string& a_region, std::string* a_source)
		{
			std::lock_guard l(g_effLock);
			if (g_effKey != g_lt.key) {
				return {};
			}
			if (auto it = g_eff.find(a_region); it != g_eff.end()) {
				if (a_source) {
					*a_source = it->second.source;
				}
				return it->second.preset;
			}
			return {};
		}

		// a real preset name to start tuning from (a Quick distribute blend "A ~ B 63%" starts from A)
		std::string StartPreset(const std::string& a_region)
		{
			auto assigned = AssignedPreset(a_region);
			if (!assigned.empty()) {
				return assigned;
			}
			auto eff = EffectivePreset(a_region, nullptr);
			if (auto t = eff.find(" ~ "); t != std::string::npos) {
				eff = eff.substr(0, t);
			}
			auto& store = Store::Get();
			std::lock_guard g(store.lock);
			if (!eff.empty() && PresetLibrary::Get().Find(a_region, eff)) {
				return eff;
			}
			return PresetLibrary::Get().Find(a_region, "Normal") ? std::string("Normal") : std::string{};
		}

		void AssignLive(const std::string& a_region, const std::string& a_preset)
		{
			Snapshot();
			Store::Get().Assign(g_lt.key, g_lt.name, a_region, a_preset);
			ApplySoon(0.1f);
			SetText(g_liveMsg, a_preset.empty() ? RegionLabel(a_region) + ": back to rules / groups / normal" : RegionLabel(a_region) + ": " + a_preset + " on " + g_lt.name);
		}

		// ---- animations (Animations.ini: [Group] Name = animation event)
		struct AnimGroup
		{
			std::string name;
			std::vector<std::pair<std::string, std::string>> items;  // label -> event
			std::string source;                                      // where the list came from (tooltip)
		};
		char g_animFilter[48]{};
		std::vector<AnimGroup> g_anims;
		bool g_animsLoaded{ false };
		int g_animGroup{ 0 }, g_animItem{ 0 };
		bool g_animCycle{ false };
		float g_animEvery{ 4.0f };
		std::atomic<std::uint64_t> g_animGen{ 0 };
		std::atomic<bool> g_animPlaying{ false };
		std::string g_animNow;

		// 1.8.2: every installed FNIS idle list (pose packs such as GSPoses, Sonder's Variety Poses, any other idle pack).
		// Data/meshes/actors/character/animations/<Mod>/FNIS_<Mod>_List.txt, lines "b -opts Event File.hkx" or "o ... Prop".
		// Only basic (b) and animated-object (o) idles: no paired, sequence, furniture or sex-scene entries.
		std::string FnisGroupName(const std::string& a_folder)
		{
			static const std::pair<const char*, const char*> kNames[] = {
				{ "GSPoser", "GSPoses" },
				{ "SDB_Variety_Poses", "Sonder's Variety Poses" },
			};
			for (auto& [folder, name] : kNames) {
				if (Util::IEquals(a_folder, folder)) {
					return name;
				}
			}
			return "FNIS: " + a_folder;
		}

		bool FnisKnownPosePack(const std::string& a_folder)
		{
			return Util::IEquals(a_folder, "GSPoser") || Util::IEquals(a_folder, "SDB_Variety_Poses") || Util::IContains(a_folder, "pose");
		}

		std::vector<AnimGroup> ScanFnisLists(const std::vector<std::string>& a_hidden)
		{
			std::vector<std::pair<bool, AnimGroup>> found;  // (pose pack, group)
			const std::filesystem::path root{ "Data/meshes/actors/character/animations" };
			std::error_code ec;
			if (!std::filesystem::exists(root, ec)) {
				return {};
			}
			for (std::filesystem::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
				if (!it->is_directory(ec)) {
					continue;
				}
				const auto folder = it->path().filename().string();
				if (std::any_of(a_hidden.begin(), a_hidden.end(), [&](const std::string& h) { return Util::IEquals(h, folder); })) {
					continue;
				}
				std::error_code ec2;
				for (std::filesystem::directory_iterator f(it->path(), ec2), fend; !ec2 && f != fend; f.increment(ec2)) {
					const auto fname = f->path().filename().string();
					if (!f->is_regular_file(ec2) || !Util::IStartsWith(fname, "FNIS_") || !Util::IContains(fname, "_List") || !Util::IEquals(f->path().extension().string(), ".txt")) {
						continue;
					}
					std::ifstream in(f->path());
					if (!in) {
						continue;
					}
					AnimGroup g;
					g.name = FnisGroupName(folder);
					g.source = "FNIS list: " + folder + "\\" + fname;
					std::string line;
					while (std::getline(in, line)) {
						if (!line.empty() && line.back() == '\r') {
							line.pop_back();
						}
						std::istringstream ls(line);
						std::vector<std::string> tok;
						for (std::string t; ls >> t;) {
							tok.push_back(t);
						}
						if (tok.size() < 3) {
							continue;
						}
						const bool basic = Util::IEquals(tok[0], "b");
						const bool prop = Util::IEquals(tok[0], "o");
						if (!basic && !prop) {
							continue;  // paired / sequence / furniture / chair ... entries
						}
						const std::size_t ev = tok[1].starts_with("-") ? 2 : 1;
						if (ev >= tok.size()) {
							continue;
						}
						g.items.push_back({ tok[ev] + (prop ? "  (with prop)" : ""), tok[ev] });
					}
					if (!g.items.empty()) {
						found.push_back({ FnisKnownPosePack(folder), std::move(g) });
					}
				}
			}
			std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) {
				if (a.first != b.first) {
					return a.first;  // pose packs first
				}
				return Util::Lower(a.second.name) < Util::Lower(b.second.name);
			});
			std::vector<AnimGroup> out;
			for (auto& [_, g] : found) {
				out.push_back(std::move(g));
			}
			return out;
		}

		void LoadAnims()
		{
			g_animsLoaded = true;
			g_anims.clear();
			bool scanFnis = true;
			std::vector<std::string> hidden;
			for (auto file : { kRootDir / "Animations.ini", kRootDir / "UserAnimations.ini" }) {
				for (auto& e : Util::ParseIni(file)) {
					if (Util::IEquals(e.section, "Settings")) {
						if (Util::IEquals(e.key, "ScanFnisLists")) {
							scanFnis = Util::ParseBool(e.value, true);
						} else if (Util::IEquals(e.key, "HideFnisFolders")) {
							for (auto& h : Util::SplitList(e.value)) {
								if (!Util::Trim(h).empty()) {
									hidden.push_back(Util::Trim(h));
								}
							}
						}
						continue;
					}
					if (e.section.empty() || e.key.empty() || Util::Trim(e.value).empty()) {
						continue;
					}
					auto it = std::find_if(g_anims.begin(), g_anims.end(), [&](const AnimGroup& g) { return Util::IEquals(g.name, e.section); });
					if (it == g_anims.end()) {
						g_anims.push_back({ e.section, {} });
						it = g_anims.end() - 1;
					}
					it->items.push_back({ e.key, Util::Trim(e.value) });
					it->source = file.filename().string();
				}
			}
			if (scanFnis) {
				NBCPP_TRY_BEGIN
				auto fnis = ScanFnisLists(hidden);
				std::size_t n = 0;
				for (auto& g : fnis) {
					n += g.items.size();
					g_anims.push_back(std::move(g));
				}
				Log::Info(std::format("Live panel: {} animation group(s), {} idle(s) from FNIS lists", fnis.size(), n));
				NBCPP_TRY_END("LoadAnims FNIS scan")
			}
			g_animGroup = 0;
			g_animItem = 0;
		}

		void SendAnim(const std::string& a_key, const std::string& a_event)
		{
			Scheduler::Schedule("live:animsend", 0.0f, [a_key, a_event]() {
				if (auto a = Game::FindActor(a_key)) {
					a->NotifyAnimationGraph(RE::BSFixedString(a_event.c_str()));
				}
			});
		}

		// plays item a_index of the group, repeats / cycles until Stop
		void PlayLoop(std::uint64_t a_gen, std::string a_key, std::vector<std::pair<std::string, std::string>> a_items, std::size_t a_index, bool a_cycle, float a_every)
		{
			if (a_gen != g_animGen.load() || a_items.empty()) {
				return;
			}
			const auto& it = a_items[a_index % a_items.size()];
			if (auto a = Game::FindActor(a_key)) {
				a->NotifyAnimationGraph(RE::BSFixedString(it.second.c_str()));
			}
			{
				std::lock_guard l(g_textLock);
				g_animNow = it.first;
			}
			const std::size_t next = a_cycle ? a_index + 1 : a_index;  // not cycling: send the same event again (idles end by themselves)
			Scheduler::Schedule("live:anim", std::max(1.0f, a_every), [a_gen, a_key, a_items, next, a_cycle, a_every]() {
				PlayLoop(a_gen, a_key, a_items, next, a_cycle, a_every);
			});
		}

		void StartAnim()
		{
			if (!g_ltHas || g_anims.empty()) {
				return;
			}
			const auto& grp = g_anims[static_cast<std::size_t>(std::clamp(g_animGroup, 0, static_cast<int>(g_anims.size()) - 1))];
			if (grp.items.empty()) {
				return;
			}
			const auto gen = ++g_animGen;
			g_animPlaying = true;
			const std::size_t start = g_animCycle ? 0 : static_cast<std::size_t>(std::clamp(g_animItem, 0, static_cast<int>(grp.items.size()) - 1));
			auto key = g_lt.key;
			auto items = grp.items;
			const bool cycle = g_animCycle;
			const float every = g_animEvery;
			Scheduler::Schedule("live:anim", 0.0f, [gen, key, items, start, cycle, every]() { PlayLoop(gen, key, items, start, cycle, every); });
		}

		void StopAnim()
		{
			++g_animGen;
			g_animPlaying = false;
			if (g_ltHas) {
				SendAnim(g_lt.key, "IdleForceDefaultState");
			}
			std::lock_guard l(g_textLock);
			g_animNow.clear();
		}

		void PickTarget()
		{
			auto snap = Game::GetSnapshot();
			if (g_ltPending != 0 && snap.generation > g_ltGen) {
				Game::ActorInfo pick = g_ltPending == 1 ? snap.player : snap.console;
				if (g_ltPending == 2 && pick.key.empty() && !snap.nearby.empty()) {
					pick = snap.nearby.front();  // nothing selected in the console: the closest NPC
				}
				if (!pick.key.empty()) {
					if (g_animPlaying) {
						StopAnim();
					}
					g_lt = pick;
					g_ltHas = true;
					RefreshEffective();
				}
				g_ltPending = 0;
			}
			if (Button("Closest / console")) {
				g_ltPending = 2;
				g_ltGen = snap.generation;
				Game::RequestRefresh();
			}
			Tip("The NPC selected in the console (~), else the closest NPC.");
			SameLine();
			if (Button("Me")) {
				g_ltPending = 1;
				g_ltGen = snap.generation;
				Game::RequestRefresh();
			}
			SameLine();
			SetNextItemWidth(220.0f);
			if (BeginCombo("##ltnear", g_ltHas ? g_lt.name.c_str() : "(pick an NPC)")) {
				if (snap.nearby.empty()) {
					Game::RequestRefresh();
					TextDisabled("Nobody nearby (refreshing...)");
				}
				for (auto& a : snap.nearby) {
					auto label = std::format("{}  ({:.0f})##{}", a.name, a.distance, a.key);
					if (Selectable(label.c_str(), g_ltHas && a.key == g_lt.key)) {
						if (g_animPlaying) {
							StopAnim();
						}
						g_lt = a;
						g_ltHas = true;
						RefreshEffective();
					}
				}
				EndCombo();
			}
		}

		bool Slider(const char* a_label, float& a_v, float a_min, float a_max, const char* a_tip)
		{
			SetNextItemWidth(200.0f);
			bool ch = SliderFloat(a_label, &a_v, a_min, a_max, "x%.2f");
			Tip(a_tip);
			return ch;
		}

		void TuneSection(const std::string& a_region)
		{
			auto& store = Store::Get();
			Tweak tw;
			bool assigned = false;
			{
				std::lock_guard g(store.lock);
				if (auto it = store.npcs.find(g_lt.key); it != store.npcs.end()) {
					assigned = it->second.regions.count(a_region) > 0;
					if (auto t = it->second.tweaks.find(a_region); t != it->second.tweaks.end()) {
						tw = t->second;
					}
				}
			}
			auto& s = tw.simple;
			// the three simple sliders: Bounce, Softness (range up + stiffness down), Calm down (damping)
			float softness = s.range;
			bool ch = false;
			ch |= Slider("Bounce", s.bounce, 0.0f, 3.0f, "How strongly the body part reacts to movement (amplitude).");
			if (Slider("Softness", softness, 0.3f, 3.0f, "Moves further and gives more (range up, stiffness down).")) {
				s.range = softness;
				s.stiffness = 1.0f / std::max(0.3f, softness);
				ch = true;
			}
			ch |= Slider("Calm down", s.damping, 0.2f, 3.0f, "How fast the movement settles (damping). Higher = calmer.");
			Checkbox("Show every slider", &g_lAllSliders);
			if (g_lAllSliders) {
				ch |= Slider("Up / down", s.upDown, 0.0f, 3.0f, "linearZ");
				ch |= Slider("Side to side", s.sideToSide, 0.0f, 3.0f, "linearX");
				ch |= Slider("Front / back", s.frontBack, 0.0f, 3.0f, "linearY");
				ch |= Slider("Rotation", s.rotation, 0.0f, 3.0f, "rotational");
				ch |= Slider("Stiffness", s.stiffness, 0.2f, 3.0f, "stiffness");
				ch |= Slider("Range", s.range, 0.2f, 3.0f, "max / min offsets");
				ch |= Slider("Spread", s.spread, 0.0f, 3.0f, "spread forces");
				ch |= Slider("Tip movement", s.tipMovement, 0.0f, 3.0f, "chain bones 2+");
				SetNextItemWidth(200.0f);
				ch |= SliderFloat("Sag", &s.sag, -5.0f, 5.0f, "%+.2f");
				Tip("gravityBias: pull down (added).");
				SetNextItemWidth(200.0f);
				ch |= SliderFloat("Lift", &s.lift, -5.0f, 5.0f, "%+.2f");
				Tip("gravityCorrection: rest position up (added).");
			}
			if (ch) {
				if (!assigned) {
					// tuning needs an assignment: start from what the NPC uses now
					Snapshot();
					store.Assign(g_lt.key, g_lt.name, a_region, StartPreset(a_region));
				}
				store.SetTweak(g_lt.key, a_region, tw);
				if (g_lAuto) {
					ApplySoon(0.6f);  // debounced: one CBPC reload after you stop dragging
				}
			}
			if (Button("Reset sliders")) {
				Snapshot();
				store.SetTweak(g_lt.key, a_region, Tweak{});
				ApplySoon(0.1f);
			}
			SameLine();
			Checkbox("Apply while dragging", &g_lAuto);
			Tip("Every apply reloads CBPC once (a tiny twitch). Off: press Apply now.");
			if (!g_lAuto) {
				SameLine();
				if (GoButton("Apply now")) {
					ApplySoon(0.0f);
				}
			}
			// save as preset
			SetNextItemWidth(200.0f);
			InputText("##savename", g_lSaveName, sizeof(g_lSaveName));
			SameLine();
			if (Button("Save as my preset")) {
				const std::string name = Util::Trim(g_lSaveName);
				const auto base = StartPreset(a_region);
				std::string msg;
				if (name.empty()) {
					msg = "Type a name first.";
				} else {
					Preset p;
					{
						std::lock_guard g(store.lock);
						if (auto bp = PresetLibrary::Get().Find(a_region, base)) {
							p = *bp;
						}
					}
					p.name = name;
					p.region = a_region;
					p.builtin = false;
					p.user = true;
					p.description = "Made in the live preview panel from " + (base.empty() ? std::string("normal") : base);
					// the sliders become part of the preset (factors multiply, sag / lift add)
					auto& d = p.simple;
					const auto& t = tw.simple;
					d.bounce *= t.bounce; d.upDown *= t.upDown; d.sideToSide *= t.sideToSide; d.frontBack *= t.frontBack;
					d.rotation *= t.rotation; d.stiffness *= t.stiffness; d.damping *= t.damping; d.range *= t.range;
					d.spread *= t.spread; d.tipMovement *= t.tipMovement; d.sag += t.sag; d.lift += t.lift;
					bool saved = false;
					{
						std::lock_guard g(store.lock);
						saved = PresetLibrary::Get().SaveUser(p, msg);
					}
					if (saved) {
						Snapshot();
						store.Assign(g_lt.key, g_lt.name, a_region, name);
						store.SetTweak(g_lt.key, a_region, Tweak{});
						ApplySoon(0.1f);
						msg = "Saved '" + name + "' (My presets) and gave it to " + g_lt.name + ".";
						g_lSaveName[0] = 0;
					}
				}
				SetText(g_liveMsg, msg);
			}
		}

		void __stdcall RenderLiveWindow()
		{
			NBCPP_TRY_BEGIN
			if (!g_liveWin) {
				return;
			}
			const auto& cfg = Config();
			// mouse off with the same key while the window has the input (ImGui sees the key, the game does not)
			if (g_mouse && cfg.liveMouseKey != 0) {
				const std::pair<std::uint32_t, ImGuiKey> kKeys[] = { { 56, ImGuiKey_LeftAlt }, { 184, ImGuiKey_RightAlt }, { 29, ImGuiKey_LeftCtrl }, { 42, ImGuiKey_LeftShift }, { 67, ImGuiKey_F9 } };
				for (auto& [code, key] : kKeys) {
					if (code == cfg.liveMouseKey && IsKeyPressed(key, false)) {
						SetLiveMouse(false);
					}
				}
			}
			auto* io = GetIO();
			const float w = io ? io->DisplaySize.x : 1920.0f;
			SetNextWindowPos(ImVec2(w - 540.0f, 60.0f), ImGuiCond_FirstUseEver);
			SetNextWindowSize(ImVec2(500.0f, 680.0f), ImGuiCond_FirstUseEver);
			SetNextWindowBgAlpha(0.93f);
			bool open = true;
			if (Begin("NBCPP - Live preview (game keeps running)##nbcppLive", &open, ImGuiWindowFlags_NoCollapse)) {
				if (g_mouse) {
					if (Button("Mouse off (back to the game)")) {
						SetLiveMouse(false);
					}
				} else {
					TextColored(kYellow, "Press %s for the mouse.", cfg.liveMouseKey ? KeyNameOf(cfg.liveMouseKey).c_str() : "(no key set)");
				}
				SameLine();
				TextDisabled(Config().enabled ? "" : "NBCPP is OFF");

				SeparatorText("Who");
				PickTarget();
				if (!g_ltHas) {
					TextDisabled("Pick an NPC to start.");
				} else {
					// ---- animation
					if (!g_animsLoaded) {
						LoadAnims();
					}
					SeparatorText("Preview animation");
					if (g_anims.empty()) {
						TextDisabled("No animations listed (NBCPP\\Animations.ini / UserAnimations.ini).");
					} else {
						g_animGroup = std::clamp(g_animGroup, 0, static_cast<int>(g_anims.size()) - 1);
						auto& grp = g_anims[static_cast<std::size_t>(g_animGroup)];
						SetNextItemWidth(170.0f);
						if (BeginCombo("##agrp", grp.name.c_str())) {
							for (int i = 0; i < static_cast<int>(g_anims.size()); ++i) {
								const auto& gi = g_anims[static_cast<std::size_t>(i)];
								auto label = std::format("{}  ({})##ag{}", gi.name, gi.items.size(), i);
								if (Selectable(label.c_str(), i == g_animGroup)) {
									g_animGroup = i;
									g_animItem = 0;
									g_animFilter[0] = 0;
								}
								Tip(gi.source);
							}
							EndCombo();
						}
						SameLine();
						BeginDisabled(g_animCycle || grp.items.empty());
						SetNextItemWidth(190.0f);
						g_animItem = std::clamp(g_animItem, 0, std::max(0, static_cast<int>(grp.items.size()) - 1));
						if (BeginCombo("##aitem", grp.items.empty() ? "(empty)" : grp.items[static_cast<std::size_t>(g_animItem)].first.c_str())) {
							SetNextItemWidth(170.0f);
							InputText("search##afilter", g_animFilter, sizeof(g_animFilter));
							const std::string filter = Util::Trim(g_animFilter);
							for (int i = 0; i < static_cast<int>(grp.items.size()); ++i) {
								const auto& lbl = grp.items[static_cast<std::size_t>(i)].first;
								if (!filter.empty() && !Util::IContains(lbl, filter)) {
									continue;
								}
								auto id = std::format("{}##ai{}", lbl, i);
								if (Selectable(id.c_str(), i == g_animItem)) {
									g_animItem = i;
									if (g_animPlaying && !g_animCycle) {
										StartAnim();  // pick = play right away while previewing
									}
								}
							}
							EndCombo();
						}
						EndDisabled();
						SameLine();
						BeginDisabled(g_animCycle || grp.items.size() < 2);
						if (Button("<##aprev")) {
							g_animItem = (g_animItem + static_cast<int>(grp.items.size()) - 1) % static_cast<int>(grp.items.size());
							StartAnim();
						}
						SameLine(0.0f, 2.0f);
						if (Button(">##anext")) {
							g_animItem = (g_animItem + 1) % static_cast<int>(grp.items.size());
							StartAnim();
						}
						EndDisabled();
						Tip("Previous / next pose, played right away.");
						Checkbox("Cycle through the group", &g_animCycle);
						SameLine();
						SetNextItemWidth(120.0f);
						SliderFloat("##aevery", &g_animEvery, 1.0f, 15.0f, "every %.0f s");
						Tip("Poses stand still: switching to the next one shows how the physics settles. A single idle is sent again every N seconds.");
						if (GoButton(g_animPlaying ? "Restart" : "Play")) {
							StartAnim();
						}
						SameLine();
						if (Button("Stop")) {
							StopAnim();
						}
						std::string now;
						{
							std::lock_guard l(g_textLock);
							now = g_animNow;
						}
						if (g_animPlaying && !now.empty()) {
							SameLine();
							TextDisabled("playing: %s", now.c_str());
						}
					}

					// ---- body parts
					SeparatorText("Body part");
					if (BeginTabBar("##lregions")) {
						for (auto& region : cfg.regions) {
							if (region.cbpcAliases.empty() && region.cbpcKeywords.empty()) {
								continue;
							}
							auto label = RegionLabel(region.name);
							if (BeginTabItem(label.c_str())) {
								g_lregion = region.name;
								EndTabItem();
							}
						}
						EndTabBar();
					}
					const auto& R = g_lregion;
					if (Yield::RegionYielded(R)) {
						Wrapped(kYellow, "Another physics mod took this body part over: NBCPP steps aside (More > Other Physics Mods).");
					}
					std::string source;
					const auto assigned = AssignedPreset(R);
					const auto eff = EffectivePreset(R, &source);
					TextS("Now: " + (eff.empty() ? std::string("your normal physics") : eff));
					SameLine();
					TextDisabled("%s", source.empty() ? "" : ("(" + source + ")").c_str());

					if (BeginTabBar("##lmode")) {
						if (BeginTabItem("Presets")) {
							if (BeginChild("##lplist", ImVec2(0.0f, 220.0f))) {
								if (auto pick = PresetPicker(R, assigned.empty() ? eff : assigned, "lp")) {
									AssignLive(R, *pick);
								}
							}
							EndChild();
							if (!assigned.empty() && Button("Back to groups / rules for this part")) {
								AssignLive(R, "");
							}
							TextDisabled("Click a preset: %s gets it right away.", g_lt.name.c_str());
							EndTabItem();
						}
						if (BeginTabItem("Tune")) {
							TuneSection(R);
							EndTabItem();
						}
						if (BeginTabItem("Apply to")) {
							TextWrapped("Everything you click is given to %s only (People page). To give the same preset to a whole group:", g_lt.name.c_str());
							const auto pick = assigned.empty() ? eff : assigned;
							BeginDisabled(pick.empty() || pick.find(" ~ ") != std::string::npos);
							if (Button(std::format("Use {} for {} in Quick setup", pick.empty() ? "it" : pick, RegionLabel(R)).c_str())) {
								if (!g_qs.loaded) {
									LoadQuick();
								}
								auto& pr = g_qs.parts[R];
								pr.low = pick;
								if (!g_qs.bigger) {
									pr.high = pick;
								}
								g_qs.look.clear();
								ApplyQuick(false);
								SetText(g_liveMsg, "Quick setup: " + RegionLabel(R) + " = " + pick + " (distributing...)");
							}
							EndDisabled();
							Tip("Changes the Quick setup group (who: see Start > Quick Setup) and distributes once.");
							EndTabItem();
						}
						EndTabBar();
					}

					// ---- undo
					Separator();
					BeginDisabled(g_undo.empty());
					if (Button("Undo")) {
						auto s = g_undo.back();
						g_undo.pop_back();
						Restore(s.key, s.npc);
						ApplySoon(0.1f);
						SetText(g_liveMsg, "Undone.");
					}
					EndDisabled();
					SameLine();
					BeginDisabled(!g_firstSnap.count(g_lt.key));
					if (Button("Back to before the panel")) {
						Restore(g_lt.key, g_firstSnap[g_lt.key]);
						g_firstSnap.erase(g_lt.key);
						ApplySoon(0.1f);
						SetText(g_liveMsg, g_lt.name + " is back to how it was before you opened the panel.");
					}
					EndDisabled();
					auto msg = GetText(g_liveMsg);
					if (!msg.empty()) {
						TextWrapped("%s", msg.c_str());
					}
					TextDisabled("Last apply: %s", Apply::LastStatus().substr(0, 90).c_str());
				}
			}
			End();
			if (!open) {
				OpenLivePanel(false);
			}
			NBCPP_TRY_END("UI live panel")
		}

		void __stdcall RenderLivePage()
		{
			NBCPP_TRY_BEGIN
			auto& cfg = Config();
			Title("Live preview panel");
			TopBar();
			TextWrapped("A small NBCPP window that stays on screen while the game runs (it does not pause). "
						"Pick an NPC, play an animation on it, click presets and drag the sliders: you see the physics change right away. "
						"Everything is given to that NPC only, like the People page. Undo and 'Back to before the panel' put it back.");
			if (GoButton(LivePanelOpen() ? "Close the live panel" : "Open the live panel", ImVec2(220.0f, 0.0f))) {
				OpenLivePanel(!LivePanelOpen());
			}
			TextDisabled("Then close this menu (Esc). The panel stays.");
			SeparatorText("Keys");
			bool ch = false;
			auto key = [&](const char* a_label, std::uint32_t& a_key, const char* a_tip) {
				int k = static_cast<int>(a_key);
				SetNextItemWidth(200.0f);
				if (InputInt(a_label, &k, 1, 10)) {
					a_key = static_cast<std::uint32_t>(std::clamp(k, 0, 255));
					ch = true;
				}
				Tip(a_tip);
				SameLine();
				TextDisabled("%s", KeyNameOf(a_key).c_str());
			};
			key("Open / close the panel", cfg.liveHotkey, "DirectX scan code, 0 = no key (default). Example: 67 = F9.");
			key("Mouse on / off", cfg.liveMouseKey, "Press once for the mouse in the panel, again to play. 56 = Left Alt (default), 0 = mouse always on.");
			if (ch) {
				SaveSettings();
				if (cfg.liveMouseKey == 0 && LivePanelOpen()) {
					SetLiveMouse(true);
				}
			}
			TextWrapped("While the mouse is on, your key presses go to the panel. Whether the world also pauses then depends on SKSE Menu Framework's own settings; with the mouse off the game always runs.");
			SeparatorText("Animations");
			TextWrapped("Pose and idle packs with an FNIS list (GSPoses, Sonder's Variety Poses and most other pose mods) are found automatically, one group per mod. "
						"More events: NBCPP\\UserAnimations.ini (yours, never overwritten), one  Name = animation event  per line under a [Group]. "
						"Leave packs out: [Settings] HideFnisFolders in that file. Not every event works on every NPC; Stop sends IdleForceDefaultState.");
			if (Button("Read the animation lists again")) {
				LoadAnims();
			}
			SameLine();
			TextDisabled("%zu group(s)", g_anims.size());
			NBCPP_TRY_END("UI live page")
		}
	}

	// ============================================================ public: live panel
	void OpenLivePanel(bool a_open)
	{
		if (!g_liveWin) {
			return;
		}
		g_liveWin->IsOpen = a_open;
		if (a_open) {
			SetLiveMouse(Config().liveMouseKey == 0);
			Game::RequestRefresh();
		} else {
			SetLiveMouse(false);
			if (g_animPlaying) {
				StopAnim();
			}
		}
	}

	void ToggleLivePanel() { OpenLivePanel(!LivePanelOpen()); }

	bool LivePanelOpen() { return g_liveWin && g_liveWin->IsOpen.load(); }

	void SetLiveMouse(bool a_on)
	{
		g_mouse = a_on;
		if (g_liveWin) {
			g_liveWin->BlockUserInput = a_on;
		}
	}

	bool LiveMouseOn() { return g_mouse.load(); }

	// ============================================================ registration
	void RegisterHome()
	{
		AddPage("quick", RenderQuick);
		AddPage("live", RenderLivePage);
		AddPage("othermods", RenderOtherMods);
		g_liveWin = SKSEMenuFramework::AddWindow(RenderLiveWindow, false);
		if (!g_liveWin) {
			Log::Info("Live preview panel: SKSE Menu Framework has no AddWindow (update SKSE Menu Framework)");
		}
	}

	void AddMenuItems(const std::map<std::string, PageFn>& a_pages, const std::vector<std::pair<std::string, std::string>>& a_classic)
	{
		g_classicTitles.clear();
		g_layoutBoth = FlagsApiAvailable();
		if (g_layoutBoth) {
			for (auto& it : kNewLayout) {
				if (auto p = a_pages.find(it.id); p != a_pages.end()) {
					SKSEMenuFramework::AddSectionItem(it.path, p->second);
				}
			}
		} else {
			Log::Info("Menu: this SKSE Menu Framework cannot hide pages - only the classic menu (with the new pages on top) is shown");
		}
		auto classic = a_classic;
		if (!g_layoutBoth) {
			classic.insert(classic.begin(), std::pair<std::string, std::string>("quick", "Quick Setup"));
		}
		for (auto& [id, title] : classic) {
			if (auto p = a_pages.find(id); p != a_pages.end()) {
				SKSEMenuFramework::AddSectionItem(title, p->second);
				g_classicTitles.push_back(title);
			}
		}
		UpdateMenuLayout();
	}
}
