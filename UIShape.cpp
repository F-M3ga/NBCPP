// SKSE Menu Framework pages "Dashboard", "Shape" and "GT & Scenes".
#include "UI.h"
#include "Apply.h"
#include "Backup.h"
#include "CBPCApi.h"
#include "Distribute.h"
#include "Notify.h"
#include "Perf.h"
#include "Config.h"
#include "Data.h"
#include "Game.h"
#include "Inspect.h"
#include "Integrations.h"
#include "Lab.h"
#include "Log.h"
#include "Papyrus.h"
#include "Presets.h"
#include "SelfTest.h"
#include "Shape.h"
#include "Util.h"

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

		// small coloured dot + text (status lamp)
		void Lamp(int a_state, const std::string& a_text, const std::string& a_tip = {})
		{
			const ImVec4 c = a_state > 0 ? kGreen : a_state == 0 ? kYellow : kGrey;
			auto dl = GetWindowDrawList();
			auto p = GetCursorScreenPos();
			ImDrawListManager::AddCircleFilled(dl, ImVec2(p.x + 6.0f, p.y + 9.0f), 5.0f, IM_COL32(static_cast<int>(c.x * 255), static_cast<int>(c.y * 255), static_cast<int>(c.z * 255), 255), 12);
			Dummy(ImVec2(14.0f, 16.0f));
			SameLine();
			TextUnformatted(a_text.c_str());
			Tip(a_tip);
		}

		// gradient bar small -> large with the current value and optional second marker
		void ShapeBar(const char* a_id, float a_t, float a_t2, float a_width)
		{
			auto dl = GetWindowDrawList();
			auto p = GetCursorScreenPos();
			const float h = 14.0f;
			const ImU32 left = IM_COL32(70, 120, 200, 255), right = IM_COL32(220, 120, 80, 255);
			ImDrawListManager::AddRectFilledMultiColor(dl, p, ImVec2(p.x + a_width, p.y + h), left, right, right, left);
			auto marker = [&](float t, ImU32 col) {
				if (t < 0.0f) {
					return;
				}
				const float x = p.x + std::clamp(t, 0.0f, 1.0f) * a_width;
				ImDrawListManager::AddRectFilled(dl, ImVec2(x - 2.0f, p.y - 3.0f), ImVec2(x + 2.0f, p.y + h + 3.0f), col, 1.0f, 0);
			};
			marker(a_t2, IM_COL32(170, 170, 170, 255));
			marker(a_t, IM_COL32(255, 255, 255, 255));
			PushID(a_id);
			Dummy(ImVec2(a_width, h + 4.0f));
			PopID();
		}

		std::atomic<RE::FormID> g_target{ 0 };
		std::atomic<RE::FormID> g_player{ 0 };

		void RefreshTarget()
		{
			Scheduler::Schedule("ui:target", 0.2f, []() {
				auto t = GT::TargetActor();
				g_target = t ? t->GetFormID() : 0;
				if (auto p = RE::PlayerCharacter::GetSingleton()) {
					g_player = p->GetFormID();
				}
			});
		}

		std::vector<std::string> PresetNames(const std::string& a_region)
		{
			auto& store = Store::Get();
			std::lock_guard g(store.lock);
			return PresetLibrary::Get().Names(a_region);
		}

		bool PresetCombo(const char* a_label, const std::string& a_region, std::string& a_value, float a_width = 200.0f)
		{
			bool ch = false;
			SetNextItemWidth(a_width);
			if (BeginCombo(a_label, a_value.empty() ? "(choose)" : a_value.c_str())) {
				if (Selectable("(none)", a_value.empty())) {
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

		std::string g_msg;

		// ============================================================ Dashboard
		void __stdcall RenderDashboard()
		{
			NBCPP_TRY_BEGIN
			RefreshTarget();
			auto& cfg = Config();
			PushStyleColor(ImGuiCol_Text, kAccent);
			TextUnformatted("NBCPP - NPC Body and Collision Physics Presets");
			PopStyleColor();
			TextDisabled("Status of everything NBCPP works with. Missing mods are fine: their features simply stay off.");
			UI::TopBar();  // 1.8: menu style, view, preset lists, live panel

			SeparatorText("NBCPP");
			bool on = cfg.enabled;
			if (Checkbox("NBCPP active", &on)) {
				Scheduler::Schedule("ui:enable", 0.0f, [on]() { g_msg = Apply::SetEnabled(on); });
			}
			Tip("Global on/off. Off removes NBCPP's CBPC files and puts your normal setup back.");
			UI::AdvancedToggle();
			Tip("Off: the menu only shows what most people need (Assign NPC Preset Directly, Simple Distribute Presets, Performance ...).\nOn: every setting and the (Advanced) pages. Nothing changes in the game - it only shows or hides options.");
			const bool adv = UI::AdvancedOn();

			SeparatorText("Features - switch on only what you want");
			TextDisabled(adv ? "Every feature is independent. Greyed out = the mod it needs is not installed." : "The main features. More (Shape, GT, OStim, Rules ...) with 'Show advanced settings'.");
			if (BeginTable("features", 2, ImGuiTableFlags_SizingStretchSame)) {
				bool cch = false;
				// --- presets
				if (adv) {
					TableNextColumn();
					cch |= Checkbox("Rules (presets for groups)", &cfg.rulesEnabled);
					Tip("Presets by sex, race, faction, weight ... (Advanced Distribute Preset Rules tab). Off = only presets you give to one NPC.");
				}
				TableNextColumn();
				cch |= Checkbox("Collision presets", &cfg.collisionEnabled);
				Tip("Collision part of presets. Also needed for adaptive collision.");
				TableNextColumn();
				BeginDisabled(!Env::FSMPLoaded());
				cch |= Checkbox("SMP presets", &cfg.smpEnabled);
				EndDisabled();
				Tip(Env::FSMPLoaded() ? "SMP part of presets, per NPC." : "Faster HDT-SMP is not installed.");
				// --- shape
				auto shape = Shape::Get();
				if (adv) {
				TableNextColumn();
				if (Checkbox("Shape mode", &shape.enabled)) {
					Shape::Set(shape);
					Scheduler::Schedule("ui:profiles", 0.5f, []() { g_msg = Shape::WriteProfiles(); });
				}
				Tip("Physics follow each character's body shape (Adaptive Physics to Shape tab).");
				TableNextColumn();
				bool adapt = shape.collisionMode > 0;
				BeginDisabled(!shape.enabled);
				if (Checkbox("Adaptive collision", &adapt)) {
					shape.collisionMode = adapt ? 2 : 0;
					Shape::Set(shape);
				}
				EndDisabled();
				Tip(shape.enabled ? "Collision spheres fitted to each body (Adaptive Physics to Shape > Adaptive collision)." : "Needs Shape mode (it measures the bodies).");
				// --- GT
				auto gt = GT::Get();
				TableNextColumn();
				BeginDisabled(!GT::Installed());
				if (Checkbox("GT Softbody tools", &gt.enabled)) {
					GT::Set(gt);
				}
				EndDisabled();
				Tip(GT::Installed() ? "GT presets per character, Ultra switch and GT hotkeys (Softbody and OStim tab)." : "GT Softbody is not installed.");
				// --- OStim
				auto sc = Scenes::Get();
				TableNextColumn();
				BeginDisabled(!Scenes::OStimInstalled());
				if (Checkbox("OStim integration", &sc.enabled)) {
					Scenes::Set(sc);
				}
				EndDisabled();
				Tip(Scenes::OStimInstalled() ? "What NBCPP does during OStim scenes (Softbody and OStim tab)." : "OStim is not installed.");
				}
				// --- 1.4
				TableNextColumn();
				bool dist = Distribute::Get().enabled;
				if (Checkbox("Quick distribute", &dist)) {
					Scheduler::Schedule("ui:distenable", 0.0f, [dist]() { Distribute::SetEnabled(dist); });
				}
				Tip("Physics for whole groups (women, named NPCs, followers ...) - Simple Distribute Presets tab.");
				auto perf = Perf::Get();
				if (adv) {
					TableNextColumn();
					if (Checkbox("Distance culling", &perf.cullEnabled)) {
						perf.level = Perf::kCustom;
						Perf::Set(perf, false);
					}
					Tip("Physics off for far away characters, on again when you come closer (Performance tab).");
				}
				auto nt = Notify::Get();
				TableNextColumn();
				if (Checkbox("Notifications", &nt.enabled)) {
					Notify::Set(nt);
				}
				Tip("Messages top left: which preset a character got and why (Troubleshoot: Simple Info > Notifications).");
				auto bk = Backup::Get();
				if (adv) {
					TableNextColumn();
					if (Checkbox("Automatic backups", &bk.enabled)) {
						Backup::Set(bk);
					}
					Tip("Copies of your NBCPP settings after changes (Backups tab).");
				}
				EndTable();
				if (cch) {
					std::string msg;
					SaveUserSettings(msg);
					Apply::Request(0.5f);
					g_msg = msg;
				}
			}

			SeparatorText("Your setup");
			if (BeginTable("dashlamps", 2, ImGuiTableFlags_SizingStretchSame)) {
				auto row = [](int st, const std::string& t, const std::string& tip) {
					TableNextColumn();
					Lamp(st, t, tip);
				};
				row(CBPC::GetInterface() ? 1 : -1, CBPC::GetInterface() ? "CBPC found" : "CBPC not found", "Bounce / collision physics.");
				row(Env::FSMPLoaded() ? 1 : -1, Env::FSMPLoaded() ? "Faster HDT-SMP found" : "FSMP not found (SMP features off)", "");
				row(Shape::SkeeAvailable() ? 1 : -1, Shape::SkeeAvailable() ? "RaceMenu morphs readable" : "RaceMenu morphs not readable", "Shape mode still measures meshes and weight without it.");
				const int api = Shape::CbpcApiState();
				row(api == 1 ? 1 : api == 0 ? 0 : -1, api == 1 ? "CBPC per-character profiles work" : api == 0 ? "CBPC too old for per-character profiles" : "CBPC per-character profiles: not used yet", "Needed for shape mode CBPC and OStim scene presets.");
				row(GT::Installed() ? 1 : -1, GT::Installed() ? "GT Softbody found" : "GT Softbody not installed", "");
				row(Scenes::OStimInstalled() ? 1 : -1, Scenes::OStimInstalled() ? "OStim found" : "OStim not installed", "");
				row(Env::SPSLoaded() ? 1 : -1, Env::SPSLoaded() ? "Schlong Physics Swapper found" : "SPS not installed", "NBCPP leaves the soft schlong SMP to SPS.");
				if (Shape::ShapePhysicsPresent()) {  // only shown when someone has that other mod - it is never needed
					row(0, "Shape Physics mod found (its zones are left to it)", "Both would change the same physics - NBCPP yields to it (Adaptive Physics to Shape > Advanced).");
				}
				EndTable();
			}
			if (adv) {
				TextDisabled("%s", Perf::Status().c_str());
				TextDisabled("%s", Distribute::Status().c_str());
				TextDisabled("%s | %s", Backup::Status().c_str(), Notify::Status().c_str());
			}
			if (Shape::ProfilesNeedRestart()) {
				Wrapped(kYellow, "New CBPC shape / scene profiles were written this session - restart the game once so CBPC reads them.");
			}

			if (adv || Shape::Get().enabled) {  // simple view: only with Shape mode on
				SeparatorText("Your character");
				if (auto info = Shape::InfoFor(g_player)) {
					for (int z = 0; z < Shape::kZones; ++z) {
						if (info->size[static_cast<std::size_t>(z)] < 0.0f) {
							continue;
						}
						TextUnformatted(std::format("{:<8}", Shape::ZoneName(z)).c_str());
						SameLine(90.0f);
						ShapeBar(Shape::ZoneName(z), info->t[static_cast<std::size_t>(z)], -1.0f, 220.0f);
						SameLine();
						TextDisabled("%s", info->step[static_cast<std::size_t>(z)] >= 0 ? std::format("step {}", info->step[static_cast<std::size_t>(z)]).c_str() : "");
					}
				} else {
					TextDisabled(Shape::Get().enabled ? "Not measured yet - close the menu a moment." : "Turn on Shape mode to see your body zones here.");
				}
			}

			SeparatorText("Quick tools");
			if (Button("Reset my physics")) {
				Scheduler::Schedule("ui:reset", 0.0f, []() { g_msg = GT::ResetPhysics(RE::PlayerCharacter::GetSingleton()); });
			}
			Tip("Reloads every SMP file on you = fresh simulation (instead of GT's ~ key).");
			SameLine();
			if (Button("Re-apply everything")) {
				Scheduler::Schedule("ui:apply", 0.0f, []() { g_msg = Apply::ApplyAll(true); });
			}
			SameLine();
			if (Button("Write Diagnose.txt")) {
				Scheduler::Schedule("ui:diag", 0.0f, []() {
					std::lock_guard g(Store::Get().lock);
					g_msg = Diag::WriteDiagnose();
				});
			}
			if (!g_msg.empty()) {
				Wrapped(kYellow, g_msg);
			}
			NBCPP_TRY_END("UI Dashboard")
		}

		// ============================================================ Shape
		char g_fbFile[260]{};

		void __stdcall RenderShape()
		{
			NBCPP_TRY_BEGIN
			if (!UI::AdvancedPage("Adaptive Physics to Shape: physics that follow each character's measured body (small preset to large preset) and adaptive collision.")) {
				return;
			}
			RefreshTarget();
			auto s = Shape::Get();
			bool ch = false;
			bool profilesCh = false;
			TextWrapped("Physics that follow the body: NBCPP measures each character's real body (the mesh it wears + RaceMenu/OBody/Body Change morphs + weight) "
						"and blends per zone between your SMALL preset and your LARGE preset. Works with every body changer.");
			Wrapped(s.enabled ? kGreen : kGrey, Shape::Status());
			if (Checkbox("Shape mode on", &s.enabled)) {
				ch = profilesCh = true;
			}
			SameLine();
			SetNextItemWidth(160.0f);
			if (SliderInt("Steps", &s.steps, 1, 50)) {
				ch = profilesCh = true;
			}
			Tip("How many levels between small and large (more = smoother, more CBPC profile files). 10 is plenty.");
			if (Shape::ProfilesNeedRestart()) {
				Wrapped(kYellow, "CBPC profiles changed this session: restart the game once so CBPC knows them (SMP works right away).");
			}

			const auto player = Shape::InfoFor(g_player);
			const auto target = g_target ? Shape::InfoFor(g_target) : std::nullopt;
			for (int z = 0; z < Shape::kZones; ++z) {
				const auto zi = static_cast<std::size_t>(z);
				auto& c = s.zones[zi];
				PushID(z);
				SeparatorText(Shape::ZoneName(z));
				if (Checkbox("use", &c.enabled)) {
					ch = profilesCh = true;
				}
				Tip(std::format("Blend {} presets of region '{}' by size.", Shape::ZoneName(z), c.region));
				SameLine();
				if (PresetCombo("small", c.region, c.small, 170.0f)) {
					ch = profilesCh = true;
				}
				Tip("Preset for small proportions.");
				SameLine();
				if (PresetCombo("large", c.region, c.large, 170.0f)) {
					ch = profilesCh = true;
				}
				Tip("Preset for large proportions.");
				if (c.enabled) {
					auto [lo, hi] = Shape::Thresholds(s, z);
					const float pt = player ? Shape::TFor(player->size[zi], lo, hi) : -1.0f;
					const float tt = target ? Shape::TFor(target->size[zi], lo, hi) : -1.0f;
					ShapeBar("bar", tt >= 0.0f ? tt : pt, tt >= 0.0f ? pt : -1.0f, 360.0f);
					Tip("White = the character in front of you / console selection (or you), grey = you. Left = small preset, right = large preset.");
					SameLine();
					TextDisabled("%s", std::format("small at {:.1f} | large at {:.1f}", lo, hi).c_str());
					if (Checkbox("auto thresholds", &c.autoThresholds)) {
						ch = true;
						if (!c.autoThresholds && c.largeAt <= c.smallAt) {
							c.smallAt = lo;
							c.largeAt = hi;
						}
					}
					Tip("Auto: the smallest 10% / largest 10% of the characters measured so far define small / large.");
					if (!c.autoThresholds) {
						SameLine();
						SetNextItemWidth(110.0f);
						ch |= InputFloat("small at", &c.smallAt, 0.1f, 1.0f, "%.2f");
						SameLine();
						SetNextItemWidth(110.0f);
						ch |= InputFloat("large at", &c.largeAt, 0.1f, 1.0f, "%.2f");
					}
					const auto& who = target ? target : player;
					BeginDisabled(!who || who->size[zi] < 0.0f);
					if (SmallButton("small = this character")) {
						c.autoThresholds = false;
						c.smallAt = who->size[zi];
						if (c.largeAt <= c.smallAt) {
							c.largeAt = c.smallAt * 1.3f;
						}
						ch = true;
					}
					SameLine();
					if (SmallButton("large = this character")) {
						c.autoThresholds = false;
						c.largeAt = who->size[zi];
						if (c.smallAt >= c.largeAt) {
							c.smallAt = c.largeAt * 0.75f;
						}
						ch = true;
					}
					EndDisabled();
					Tip("Look at a character (or click her in the console) whose size should be the 'small' / 'large' end.");
					SameLine();
					if (Checkbox("CBPC", &c.cbpc)) {
						ch = profilesCh = true;
					}
					SameLine();
					if (Checkbox("SMP", &c.smp)) {
						ch = true;
					}
					if (z == Shape::kSchlong) {
						TextDisabled("Schlong size = length of Genitals01-06 (SOS size). With SPS the erect schlong (CBPC) follows size; soft SMP stays SPS's.");
					}
					if (c.enabled && (c.small.empty() || c.large.empty())) {
						Wrapped(kYellow, "Choose a small and a large preset (region " + c.region + ").");
					}
				}
				PopID();
			}

			if (CollapsingHeader("Adaptive collision")) {
				TextWrapped("CBPC collision spheres follow each body: NBCPP compares the character's body (mesh + morphs) with the race's normal body, "
							"bone by bone, and moves / resizes the spheres of your collision config to fit. Your normal body keeps your config as it is.");
				int mode = s.collisionMode;
				ch |= RadioButton("Off", &mode, 0);
				SameLine();
				ch |= RadioButton("Size only", &mode, 1);
				Tip("Spheres of a zone scale with that zone's size (simple, robust).");
				SameLine();
				ch |= RadioButton("Fit to the body", &mode, 2);
				Tip("Every bone's spheres are moved and resized to where this body really is (best; falls back to size where a bone has no fit).");
				s.collisionMode = mode;
				SetNextItemWidth(160.0f);
				ch |= SliderFloat("Smallest", &s.collisionMinK, 0.3f, 1.0f, "x%.2f");
				SameLine();
				SetNextItemWidth(160.0f);
				ch |= SliderFloat("Largest", &s.collisionMaxK, 1.0f, 3.0f, "x%.2f");
				SetNextItemWidth(160.0f);
				ch |= SliderFloat("Update at most every", &s.collisionDelay, 3.0f, 120.0f, "%.0f s");
				Tip("Every collision update reloads CBPC once (a short twitch for everybody nearby).");
				if (!Config().collisionEnabled) {
					Wrapped(kYellow, "Collision presets are off in Settings & Status - adaptive collision needs them on.");
				}
				if (!s.enabled) {
					Wrapped(kGrey, "Needs Shape mode on (that is what measures the bodies). Zones do not need presets for this.");
				}
				const RE::FormID who = g_target ? g_target.load() : g_player.load();
				if (auto c = Shape::CollisionAdaptFor(who)) {
					Wrapped(kGrey, std::format("{}: {} bone(s) fitted against {}", c->name.empty() ? "this character" : c->name, c->nodes.size(), c->reference));
					if (c->signature.empty()) {
						TextDisabled("Same as the reference body - collision unchanged.");
					}
					if (BeginTable("collfit", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0, 160.0f))) {
						TableSetupColumn("bone");
						TableSetupColumn("size");
						TableSetupColumn("moved (x, y, z)");
						TableHeadersRow();
						for (auto& [bone, set] : c->nodes) {
							if (set.single.Neutral()) {
								continue;
							}
							TableNextRow();
							TableNextColumn();
							TextUnformatted(bone.c_str());
							TableNextColumn();
							TextUnformatted(std::format("x{:.2f}", set.single.k).c_str());
							TableNextColumn();
							TextUnformatted(std::format("{:.1f}, {:.1f}, {:.1f}", set.single.shift.x, set.single.shift.y, set.single.shift.z).c_str());
						}
						EndTable();
					}
				} else {
					TextDisabled("No fit for this character yet.");
				}
				if (SmallButton("Test: collision off 10 s")) {
					Scheduler::Schedule("ui:colltest", 0.0f, []() { g_msg = SelfTest::RunLive("coll_off", GT::TargetActor() ? GT::TargetActor() : RE::PlayerCharacter::GetSingleton()); });
				}
				SameLine();
				if (SmallButton("Test: collision x1.6 10 s")) {
					Scheduler::Schedule("ui:colltest", 0.0f, []() { g_msg = SelfTest::RunLive("coll_big", GT::TargetActor() ? GT::TargetActor() : RE::PlayerCharacter::GetSingleton()); });
				}
				Tip("On the character in front of you / console selection, else on you.");
			}

			if (CollapsingHeader("Advanced")) {
				SetNextItemWidth(160.0f);
				ch |= SliderFloat("Radius", &s.radius, 500.0f, 10000.0f, "%.0f units");
				Tip("NPCs within this distance are measured.");
				SetNextItemWidth(160.0f);
				ch |= SliderInt("Max characters", &s.maxActors, 1, 60);
				SetNextItemWidth(160.0f);
				ch |= SliderFloat("Scan every", &s.scanSeconds, 1.0f, 60.0f, "%.0f s");
				ch |= Checkbox("Player", &s.player);
				SameLine();
				ch |= Checkbox("NPCs", &s.npcs);
				ch |= Checkbox("Measure the worn body item (instead of the body skin)", &s.measureWorn);
				Tip("Off (default): the naked body = the real body shape. On: for body changers that equip a body item.");
				SetNextItemWidth(160.0f);
				ch |= SliderFloat("Zone bone weight", &s.zoneThreshold, 0.05f, 0.9f, "%.2f");
				Tip("How much a vertex must belong to a zone's bones to count.");
				if (Shape::ShapePhysicsPresent() && Checkbox("Leave breasts/butt/belly/thighs to the Shape Physics mod", &s.yieldToShapePhysics)) {
					ch = true;
				}
				for (int z = 0; z < Shape::kZones; ++z) {
					auto& c = s.zones[static_cast<std::size_t>(z)];
					PushID(100 + z);
					SetNextItemWidth(160.0f);
					auto& cfg = Config();
					if (BeginCombo(std::format("{} region", Shape::ZoneName(z)).c_str(), c.region.c_str())) {
						for (auto& r : cfg.regions) {
							if (Selectable(r.name.c_str(), r.name == c.region)) {
								c.region = r.name;
								c.small.clear();
								c.large.clear();
								ch = profilesCh = true;
							}
						}
						EndCombo();
					}
					SameLine();
					SetNextItemWidth(120.0f);
					if (SliderInt("own steps (0 = global)", &c.steps, 0, 50)) {
						ch = profilesCh = true;
					}
					PopID();
				}
				if (Button("Write CBPC profiles now")) {
					Scheduler::Schedule("ui:profiles", 0.0f, []() { g_msg = Shape::WriteProfiles(); });
				}
				SameLine();
				if (Button("Measure nearby now")) {
					Scheduler::Schedule("ui:scan", 0.0f, []() { Shape::ScanNow(); });
				}

				SeparatorText("Bodies (emergency mapping)");
				TextWrapped("If a body cannot be measured (in a BSA, unusual mesh), set fixed values per body file: 0 = small, 1 = large, -1 = measure.");
				ch |= Checkbox("Always use the mapping when a body has one", &s.forceFallback);
				for (auto& b : Shape::Bodies()) {
					PushID(b.file.c_str());
					const bool bad = b.status.rfind("ok", 0) != 0 && b.status != "loading...";
					TextColored(bad ? kYellow : kGrey, "%s", b.file.c_str());
					SameLine();
					TextDisabled("%s", std::format("({} char.) {}", b.users, b.status).c_str());
					SameLine();
					if (!s.fallback.count(b.file) && SmallButton("map")) {
						s.fallback[b.file] = { -1, -1, -1, -1, -1 };
						ch = true;
					}
					PopID();
				}
				std::string remove;
				for (auto& [file, v] : s.fallback) {
					PushID(file.c_str());
					TextUnformatted(file.c_str());
					for (int z = 0; z < Shape::kZones; ++z) {
						SameLine();
						SetNextItemWidth(70.0f);
						ch |= SliderFloat(std::format("##{}", z).c_str(), &v[static_cast<std::size_t>(z)], -1.0f, 1.0f, std::format("{} %.1f", Shape::ZoneName(z)[0]).c_str());
					}
					SameLine();
					if (SmallButton("x")) {
						remove = file;
					}
					PopID();
				}
				if (!remove.empty()) {
					s.fallback.erase(remove);
					ch = true;
				}
				SetNextItemWidth(300.0f);
				InputTextWithHint("##fb", "actors\\character\\character assets\\femalebody_0.nif", g_fbFile, sizeof(g_fbFile));
				SameLine();
				if (Button("Add mapping") && g_fbFile[0]) {
					s.fallback[Util::Lower(Util::Trim(g_fbFile))] = { -1, -1, -1, -1, -1 };
					ch = true;
				}
			}

			if (CollapsingHeader("Measured characters")) {
				if (BeginTable("shapeactors", 8, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0, 260.0f))) {
					TableSetupColumn("Character");
					for (int z = 0; z < Shape::kZones; ++z) {
						TableSetupColumn(Shape::ZoneName(z));
					}
					TableSetupColumn("source");
					TableSetupColumn("body");
					TableHeadersRow();
					for (auto& a : Shape::Actors()) {
						TableNextRow();
						TableNextColumn();
						TextUnformatted(a.name.c_str());
						for (int z = 0; z < Shape::kZones; ++z) {
							const auto zi = static_cast<std::size_t>(z);
							TableNextColumn();
							if (a.size[zi] < 0.0f) {
								TextDisabled("-");
							} else {
								TextColored(a.yielded[zi] ? kGrey : kAccent, "%s", std::format("{:.1f}{}", a.size[zi], a.step[zi] >= 0 ? std::format(" #{}", a.step[zi]) : "").c_str());
								Tip(a.yielded[zi] ? "left to the Shape Physics mod" : std::format("t = {:.2f}, CBPC profile {}", a.t[zi], a.cbpcApplied[zi]));
							}
						}
						TableNextColumn();
						TextUnformatted(a.source.c_str());
						Tip(a.note);
						TableNextColumn();
						TextDisabled("%s", a.body.c_str());
					}
					EndTable();
				}
			}

			if (ch) {
				Shape::Set(s);
			}
			if (profilesCh) {
				Scheduler::Schedule("ui:profiles", 1.5f, []() { g_msg = Shape::WriteProfiles(); });
			}
			if (!g_msg.empty()) {
				Wrapped(kYellow, g_msg);
			}
			NBCPP_TRY_END("UI Shape")
		}

		// ============================================================ GT & Scenes
		char g_gtKey[128]{};
		std::string g_gtFile;
		std::vector<std::string> g_gtFiles;
		bool g_gtLoaded{ false };

		// DirectX scan code -> readable key name (common keys)
		std::string KeyName(std::uint32_t a_key)
		{
			if (a_key == 0) {
				return "(off)";
			}
			static const std::map<std::uint32_t, const char*> names{
				{ 0x01, "Esc" }, { 0x0E, "Backspace" }, { 0x0F, "Tab" }, { 0x1C, "Enter" }, { 0x1D, "Left Ctrl" }, { 0x29, "~ (console!)" }, { 0x2A, "Left Shift" },
				{ 0x36, "Right Shift" }, { 0x38, "Left Alt" }, { 0x39, "Space" }, { 0x3A, "Caps Lock" }, { 0x3B, "F1" }, { 0x3C, "F2" }, { 0x3D, "F3" }, { 0x3E, "F4" },
				{ 0x3F, "F5" }, { 0x40, "F6" }, { 0x41, "F7" }, { 0x42, "F8" }, { 0x43, "F9" }, { 0x44, "F10" }, { 0x57, "F11" }, { 0x58, "F12" }, { 0x45, "Num Lock" },
				{ 0x46, "Scroll Lock" }, { 0x47, "Num 7" }, { 0x48, "Num 8" }, { 0x49, "Num 9" }, { 0x4A, "Num -" }, { 0x4B, "Num 4" }, { 0x4C, "Num 5" }, { 0x4D, "Num 6" },
				{ 0x4E, "Num +" }, { 0x4F, "Num 1" }, { 0x50, "Num 2" }, { 0x51, "Num 3" }, { 0x52, "Num 0" }, { 0x53, "Num ." }, { 0x9C, "Num Enter" }, { 0x9D, "Right Ctrl" },
				{ 0xB5, "Num /" }, { 0xB8, "Right Alt" }, { 0xC7, "Home" }, { 0xC8, "Up" }, { 0xC9, "Page Up" }, { 0xCB, "Left" }, { 0xCD, "Right" }, { 0xCF, "End" },
				{ 0xD0, "Down" }, { 0xD1, "Page Down" }, { 0xD2, "Insert" }, { 0xD3, "Delete" }
			};
			if (auto it = names.find(a_key); it != names.end()) {
				return it->second;
			}
			static const char* row1 = "1234567890-=";   // 0x02..0x0D
			static const char* row2 = "QWERTYUIOP[]";   // 0x10..0x1B
			static const char* row3 = "ASDFGHJKL;'";    // 0x1E..0x28
			static const char* row4 = "ZXCVBNM,./";     // 0x2C..0x35
			if (a_key >= 0x02 && a_key <= 0x0D) return std::string(1, row1[a_key - 0x02]);
			if (a_key >= 0x10 && a_key <= 0x1B) return std::string(1, row2[a_key - 0x10]);
			if (a_key >= 0x1E && a_key <= 0x28) return std::string(1, row3[a_key - 0x1E]);
			if (a_key >= 0x2C && a_key <= 0x35) return std::string(1, row4[a_key - 0x2C]);
			return std::format("key {}", a_key);
		}

		void KeyInput(const char* a_label, std::uint32_t& a_key, bool& a_ch, const char* a_tip)
		{
			int k = static_cast<int>(a_key);
			SetNextItemWidth(220.0f);  // room for the number and the -/+ buttons
			if (InputInt(a_label, &k, 1, 10)) {
				a_key = static_cast<std::uint32_t>(std::clamp(k, 0, 511));
				a_ch = true;
			}
			Tip(a_tip);
			SameLine();
			TextDisabled("%s", KeyName(a_key).c_str());
		}

		void __stdcall RenderIntegrations()
		{
			NBCPP_TRY_BEGIN
			if (!UI::AdvancedPage("Softbody and OStim: GT Softbody tools, GT Ultra and what NBCPP does during OStim scenes.")) {
				return;
			}
			RefreshTarget();
			if (!g_gtLoaded) {
				g_gtLoaded = true;
				g_gtFiles = GT::PresetFiles();
			}
			auto gt = GT::Get();
			bool gch = false;
			SeparatorText("GT Softbody");
			for (auto& f : GT::Checks()) {
				const ImVec4 c = f.level == Diag::Level::Ok ? kGreen : f.level == Diag::Level::Warn ? kYellow : f.level == Diag::Level::Bad ? kRed : kGrey;
				Wrapped(c, std::string(Diag::LevelTag(f.level)) + "  " + f.text);
			}
			Wrapped(kGrey, "Last: " + GT::LastStatus());
			BeginDisabled(!GT::Installed());
			gch |= Checkbox("Use GT Softbody tools", &gt.enabled);
			Tip("Master switch for GT presets, Ultra and the GT hotkeys. Off = NBCPP leaves GT Softbody completely alone\n"
				"(Ultra characters get their own skin back; the list is kept for when you switch on again).");
			EndDisabled();
			BeginDisabled(!GT::Installed() || !gt.enabled);
			if (TreeNode("GT presets per character")) {
				gch |= Checkbox("Apply these presets", &gt.applyPresets);
				Tip("NBCPP loads the chosen GT xml on these characters (GT's 'exclude' spell is respected). Set GT's own weight mode to Disable.");
				std::string remove;
				for (auto& [k, f] : gt.presets) {
					PushID(k.c_str());
					if (SmallButton("x")) {
						remove = k;
					}
					SameLine();
					TextUnformatted((k + "  ->  " + f).c_str());
					PopID();
				}
				if (!remove.empty()) {
					gt.presets.erase(remove);
					gch = true;
				}
				SetNextItemWidth(220.0f);
				InputTextWithHint("##gtkey", "player / NPC key / race:EditorID", g_gtKey, sizeof(g_gtKey));
				SameLine();
				if (SmallButton("target")) {
					Scheduler::Schedule("ui:gtkey", 0.0f, []() {
						if (auto a = GT::TargetActor()) {
							std::snprintf(g_gtKey, sizeof(g_gtKey), "%s", Game::KeyFor(a).c_str());
						}
					});
				}
				Tip("Fill in the character in front of you / console selection.");
				SameLine();
				SetNextItemWidth(200.0f);
				if (BeginCombo("##gtfile", g_gtFile.empty() ? "(GT file)" : g_gtFile.c_str())) {
					for (auto& f : g_gtFiles) {
						if (Selectable(f.c_str(), f == g_gtFile)) {
							g_gtFile = f;
						}
					}
					EndCombo();
				}
				SameLine();
				if (Button("Add") && g_gtKey[0] && !g_gtFile.empty()) {
					gt.presets[Util::Trim(g_gtKey)] = g_gtFile;
					gch = true;
				}
				if (Button("Apply GT presets now")) {
					Scheduler::Schedule("ui:gtapply", 0.0f, []() { g_msg = GT::ApplyPresetsNearby(); });
				}
				TreePop();
			}
			if (TreeNode("GT Ultra")) {
				const auto problem = GT::UltraProblem();
				if (!problem.empty()) {
					Wrapped(kYellow, problem);
				}
				BeginDisabled(!problem.empty());
				if (Button("Ultra on/off: me")) {
					Scheduler::Schedule("ui:ultra", 0.0f, []() { g_msg = GT::ToggleUltra(RE::PlayerCharacter::GetSingleton()); });
				}
				SameLine();
				if (Button("Ultra on/off: character in front of me")) {
					Scheduler::Schedule("ui:ultra", 0.0f, []() { g_msg = GT::ToggleUltra(GT::TargetActor()); });
				}
				EndDisabled();
				Tip("Player and unique NPCs only. Remembered for all saves; switching back restores the normal GT body.");
				for (auto& k : gt.ultra) {
					BulletText("%s", k.c_str());
				}
				TreePop();
			}
			EndDisabled();
			SeparatorText("Hotkeys (DirectX scan codes, 0 = off)");
			KeyInput("Ultra: me", gt.ultraPlayerKey, gch, "e.g. 71 = Num7");
			SameLine();
			KeyInput("Ultra: in front", gt.ultraTargetKey, gch, "e.g. 72 = Num8");
			SameLine();
			KeyInput("Reset physics", gt.resetKey, gch, "e.g. 73 = Num9 - resets the character in front of you, else you.\nNBCPP's newer reset (own hotkey, events, guard, leaves schlong files to SPS): tab (Auto) Reset Physics.");
			if (gch) {
				GT::Set(gt);
			}

			SeparatorText("OStim scenes");
			auto sc = Scenes::Get();
			bool sch = false;
			if (!Scenes::OStimInstalled()) {
				TextDisabled("OStim is not installed - nothing to do here.");
			}
			BeginDisabled(!Scenes::OStimInstalled());
			sch |= Checkbox("Complete ignore NBCPP in OStim scenes", &sc.ignoreNbcpp);
			Tip("NBCPP changes nothing for characters in a scene: no SMP swaps, no CBPC reloads, no culling, no scene options.\n"
				"An Apply or other change during a scene writes its files but CBPC reloads after the scene.\n"
				"Overrides 'Use OStim integration' below while a scene runs.");
			Indent();
			BeginDisabled(!sc.ignoreNbcpp);
			sch |= Checkbox("Use pre-NBCPP physics in scenes", &sc.preNbcpp);
			Tip("During a scene these characters have the physics they would have without NBCPP: NBCPP's CBPC files leave them out,\n"
				"their original SMP files come back, engine choices and shape profiles pause. Only OStim, SPS and your other mods move them.\n"
				"Costs one physics reload at the start and one at the end of the scene (a short reset) - none during it.");
			EndDisabled();
			Unindent();
			if (sc.ignoreNbcpp) {
				TextDisabled(sc.preNbcpp ? "Scenes: physics as without NBCPP." : "Scenes: NBCPP waits until the scene ends.");
			}
			BeginDisabled(sc.ignoreNbcpp);
			sch |= Checkbox("Use OStim integration", &sc.enabled);
			Tip("What NBCPP does in scenes (the options below).\nAlways on, also when this is off: NBCPP never swaps SMP files during a scene or right after it (no resets / T-pose flash).");
			int mode = static_cast<int>(sc.mode);
			if (RadioButton("Keep CBPC", &mode, 0)) {
				sch = true;
			}
			Tip("Characters keep CBPC during scenes. Optional scene presets below (stronger bounce, collision ...).");
			SameLine();
			std::string why;
			const bool smpOk = Scenes::SmpSwitchAvailable(&why);
			BeginDisabled(!smpOk);
			if (RadioButton("Switch 3BA to SMP", &mode, 1)) {
				sch = true;
			}
			EndDisabled();
			Tip(smpOk ? "Uses 3BA's own physics toggle at scene start and switches back afterwards (GT bodies are already SMP)." : why);
			SameLine();
			if (RadioButton("Do nothing", &mode, 2)) {
				sch = true;
			}
			sc.mode = static_cast<Scenes::Mode>(mode);
			sch |= Checkbox("Only scenes with the player", &sc.playerScenesOnly);
			SameLine();
			BeginDisabled(!GT::UltraProblem().empty());
			sch |= Checkbox("GT Ultra during scenes", &sc.ultra);
			EndDisabled();
			Tip("Leave off when GT's own OStim option ('special body') already does this.");
			if (sc.mode == Scenes::Mode::KeepCbpc && TreeNode("Scene presets (CBPC, per region)")) {
				for (auto& r : Config().regions) {
					PushID(r.name.c_str());
					std::string v = sc.presets.count(r.name) ? sc.presets[r.name] : "";
					if (PresetCombo(r.name.c_str(), r.name, v)) {
						if (v.empty()) {
							sc.presets.erase(r.name);
						} else {
							sc.presets[r.name] = v;
						}
						sch = true;
					}
					PopID();
				}
				TreePop();
			}
			EndDisabled();  // ignore NBCPP
			EndDisabled();
			if (sch) {
				Scenes::Set(sc);
			}
			Wrapped(kGrey, "Last: " + Scenes::LastStatus());
			for (auto& a : Scenes::ActiveActors()) {
				BulletText("%s", std::format("{}{}{}{}", a.name, a.cbpcScene ? " - scene presets" : "", a.toggledSmp ? " - switched to SMP" : "", a.ultra ? " - Ultra" : "").c_str());
			}
			if (!g_msg.empty()) {
				Wrapped(kYellow, g_msg);
			}
			NBCPP_TRY_END("UI GT & Scenes")
		}
	}

	namespace
	{
		int g_stWho{ 0 };  // 0 = me, 1 = character in front / console selection

		void __stdcall RenderSelfTest()
		{
			NBCPP_TRY_BEGIN
			TextWrapped("Checks every part of NBCPP on YOUR mod list. Parts you do not have show NOT USED - that is fine. "
						"Live tests switch something on one character for a few seconds and switch it back by themselves.");
			if (Button("Run all checks")) {
				Scheduler::Schedule("ui:selftest", 0.0f, []() { SelfTest::RunAll(); });
			}
			SameLine();
			if (Button("Write SelfTest.txt")) {
				Scheduler::Schedule("ui:selftestw", 0.0f, []() { g_msg = SelfTest::WriteReport(); });
			}
			Tip("SKSE\\Plugins\\NBCPP\\SelfTest.txt - send it together with Diagnose.txt when asking for help.");
			if (SelfTest::Ran()) {
				int pass = 0, warn = 0, fail = 0;
				const auto results = SelfTest::Results();
				for (auto& r : results) {
					pass += r.state == SelfTest::State::Pass;
					warn += r.state == SelfTest::State::Warn;
					fail += r.state == SelfTest::State::Fail;
				}
				Wrapped(fail ? kRed : warn ? kYellow : kGreen, std::format("{} pass, {} warn, {} fail", pass, warn, fail));
				if (BeginTable("selftest", 3, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY, ImVec2(0, 320.0f))) {
					TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed, 70.0f);
					TableSetupColumn("test", ImGuiTableColumnFlags_WidthFixed, 230.0f);
					TableSetupColumn("result");
					TableHeadersRow();
					for (auto& r : results) {
						TableNextRow();
						TableNextColumn();
						const auto c = r.state == SelfTest::State::Pass ? kGreen : r.state == SelfTest::State::Warn ? kYellow : r.state == SelfTest::State::Fail ? kRed : kGrey;
						TextColored(c, "%s", SelfTest::StateText(r.state));
						TableNextColumn();
						TextUnformatted((r.group + " / " + r.name).c_str());
						TableNextColumn();
						TextWrapped("%s", r.detail.c_str());
					}
					EndTable();
				}
			} else {
				TextDisabled("Press Run all checks.");
			}

			SeparatorText("Live tests");
			RadioButton("On me", &g_stWho, 0);
			SameLine();
			RadioButton("On the character in front of me / console selection", &g_stWho, 1);
			int col = 0;
			const bool adv = UI::AdvancedOn();
			for (auto& t : SelfTest::LiveTests()) {
				const std::string_view tid = t.id;
				if (!adv && tid != "cbpc_off" && tid != "smp_off" && tid != "coll_off" && tid != "reset") {
					continue;  // simple view: the four tests most people need
				}
				if (col++ % 4) {
					SameLine();
				}
				if (Button(t.label)) {
					const std::string id = t.id;
					const bool target = g_stWho == 1;
					Scheduler::Schedule("ui:live", 0.0f, [id, target]() {
						RE::Actor* a = target ? GT::TargetActor() : RE::PlayerCharacter::GetSingleton();
						SelfTest::RunLive(id, a);
					});
				}
				Tip(t.help);
			}
			TextDisabled("Close the menu after pressing a test - the game must run to see it.");
			UI::AdvancedHint("more live tests");
			Wrapped(kYellow, SelfTest::LastLive());
			const auto ts = Inspect::TestStatus();
			if (!ts.empty()) {
				Wrapped(kGrey, ts);
			}
			if (!g_msg.empty()) {
				Wrapped(kYellow, g_msg);
			}
			NBCPP_TRY_END("UI Self-test")
		}
	}

	std::string KeyNameOf(std::uint32_t a_scanCode)
	{
		return KeyName(a_scanCode);
	}

	void RegisterExtras()
	{
		AddPage("dashboard", RenderDashboard);
	}

	void RegisterExtras2()
	{
		AddPage("shape", RenderShape);
		AddPage("gt", RenderIntegrations);
		AddPage("selftest", RenderSelfTest);
	}
}
