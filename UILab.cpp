// SKSE Menu Framework pages "SMP Editor" and "Troubleshoot".
#include "UI.h"
#include "Config.h"
#include "Data.h"
#include "Diag.h"
#include "Integrations.h"
#include "Shape.h"
#include "Game.h"
#include "Lab.h"
#include "Log.h"
#include "Resolve.h"
#include "SmpXml.h"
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

		void TextS(const std::string& s) { TextUnformatted(s.c_str()); }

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

		ImVec4 LevelColor(Diag::Level l)
		{
			switch (l) {
			case Diag::Level::Ok:
				return kGreen;
			case Diag::Level::Info:
				return kGrey;
			case Diag::Level::Warn:
				return kYellow;
			default:
				return kRed;
			}
		}

		void ShowFinding(const Diag::Finding& f)
		{
			Wrapped(LevelColor(f.level), std::string(Diag::LevelTag(f.level)) + "  " + f.text);
		}

		// ------------------------------------------------------------ SMP Lab state of the page
		std::string g_labMsg;
		std::string g_lastSig;
		Lab::Built g_built;
		std::vector<std::string> g_fileChoices;
		std::vector<std::string> g_bases;
		bool g_listsLoaded{ false };
		char g_outFolder[512]{};
		bool g_outLoaded{ false };
		char g_saveName[64]{};
		char g_tags[256]{};
		char g_xBone[96]{ "NPC Genitals03" };
		char g_xParam[96]{ "mass" };
		char g_xValue[32]{ "x1.2" };
		std::vector<std::string> g_bakeStatus;
		std::string g_outProblem;

		void LoadLists()
		{
			g_listsLoaded = true;
			g_fileChoices = Lab::FileChoices(Lab::Get());
			g_bases = Lab::Bases();
			g_bakeStatus = Lab::BakeStatus();
			g_outProblem = Lab::OutputFolderProblem();
		}

		// optional absolute value: checkbox "set" + slider
		bool OptSlider(const char* a_label, std::optional<float>& a_v, float a_lo, float a_hi, float a_def, const char* a_fmt, const char* a_tip)
		{
			PushID(a_label);
			bool on = a_v.has_value();
			bool changed = false;
			if (Checkbox("##on", &on)) {
				a_v = on ? std::optional<float>(a_def) : std::nullopt;
				changed = true;
			}
			Tip("Off = keep the file's own value.");
			SameLine();
			SetNextItemWidth(260.0f);
			if (on) {
				float v = *a_v;
				if (SliderFloat(a_label, &v, a_lo, a_hi, a_fmt, ImGuiSliderFlags_AlwaysClamp)) {
					a_v = v;
					changed = true;
				}
			} else {
				BeginDisabled();
				float v = a_def;
				SliderFloat(a_label, &v, a_lo, a_hi, "(file value)");
				EndDisabled();
			}
			Tip(a_tip);
			PopID();
			return changed;
		}

		bool FactorSlider(const char* a_label, float& a_v, float a_lo, float a_hi, const char* a_tip, bool a_log = false)
		{
			SetNextItemWidth(260.0f);
			bool ch = SliderFloat(a_label, &a_v, a_lo, a_hi, "x%.2f", ImGuiSliderFlags_AlwaysClamp | (a_log ? ImGuiSliderFlags_Logarithmic : 0));
			Tip(a_tip);
			SameLine();
			PushID(a_label);
			if (SmallButton("1")) {
				a_v = 1.0f;
				ch = true;
			}
			Tip("Back to x1 (file value).");
			PopID();
			return ch;
		}

		bool RenderGroup(const std::string& a_nameStr, Lab::Group& g)
		{
			const char* a_name = a_nameStr.c_str();
			bool ch = false;
			PushID(a_name);
			std::string head = a_nameStr + (g.Neutral() ? "" : "  (changed)");
			static const std::map<std::string, std::string> kWhat{
				{ "Base", "Genitals01 - the root joint at the body" }, { "Shaft", "Genitals02 - 06" }, { "Scrotum", "the scrotum bones" },
				{ "Breasts", "GT breast bones (L/R Breast00, Soft_ bones)" }, { "Butt", "NPC L/R Butt" }, { "Vagina", "VaginaB1, Clitoral1, Pussy bones" },
				{ "Belly", "NPC Belly (when the file has it)" }, { "Thighs", "thigh bones (when the file has them)" }
			};
			const auto wi = kWhat.find(a_nameStr);
			const char* what = wi != kWhat.end() ? wi->second.c_str() : "";
			if (CollapsingHeader((head + "###grp").c_str(), (a_nameStr == "Shaft" || a_nameStr == "Breasts") ? ImGuiTreeNodeFlags_DefaultOpen : 0)) {
				TextDisabled("%s", what);
				ch |= FactorSlider("Weight (mass)", g.mass, 0.1f, 5.0f, "Heavier = swings more, settles slower.");
				ch |= FactorSlider("Inertia", g.inertia, 0.1f, 100.0f, "Resistance to turning. Higher = calmer, no trembling. Light bones (low inertia) with strong damping tremble.", true);
				ch |= FactorSlider("Stiffness (springs)", g.stiffness, 0.02f, 5.0f, "Springs between the bones. Lower = floppier / slappier, higher = stiffer.", true);
				ch |= FactorSlider("Follow animation", g.follow, 0.0f, 5.0f, "Springs to the GenitalsLag bones (GT style files). Lower = lags behind more, higher = sticks to the animation.\nNo effect when those springs are 0 in the file (see Resulting values) - then use Max lag behind animation.");
				ch |= FactorSlider("Joint damping", g.damping, 0.05f, 5.0f, "Brakes the joints. Lower = swings longer. Very high + light bones = trembling.", true);
				ch |= OptSlider("Gravity", g.gravity, -1.0f, 2.0f, 0.6f, "%.2f", "How much it hangs down by itself. 0 = floats, 1 = full gravity.");
				ch |= OptSlider("Body damping", g.bodyDamping, 0.0f, 0.99f, 0.3f, "%.2f", "Air resistance of the bone itself (0..0.99). Higher = slow motion feel.");
				ch |= OptSlider("Max angle up", g.up, -1.2f, 1.6f, 0.4f, "%.2f rad", "How far it may bend up (radians, 0.5 = ~30 degrees). Negative = it may not even reach neutral (stays low).\nSwap with 'Invert up / down' if it goes the wrong way.");
				ch |= OptSlider("Max angle down", g.down, -1.2f, 1.6f, 0.4f, "%.2f rad", "How far it may bend down. Lower = does not fall into the scrotum. Negative = it always stays above neutral.");
				ch |= OptSlider("Max angle sideways", g.side, 0.0f, 1.2f, 0.25f, "%.2f rad", "How far it may swing left / right.");
				ch |= OptSlider("Max lag behind animation", g.lagRange, 0.0f, 1.8f, 0.6f, "%.2f rad", "GT style files: how far each bone may lag behind its GenitalsLag bone. Lower = follows the animation more closely, higher = slappier.");
				ch |= OptSlider("Rest angle", g.rest, -0.8f, 0.8f, 0.0f, "%+.2f rad", "Where the joint springs want to be: + = up, - = down.");
				if (Button("Reset this part")) {
					g = {};
					ch = true;
				}
			}
			PopID();
			return ch;
		}

		void RenderBuiltInfo()
		{
			if (!g_built.error.empty()) {
				Wrapped(kRed, "Cannot build: " + g_built.error);
				return;
			}
			if (!Lab::IsGT(Lab::Get())) {
				const bool needsSix = Env::SPSLoaded() && Util::IContains(Lab::Get().file, "Genitals");
				TextColored(g_built.gens >= 6 ? kGreen : (needsSix ? kRed : kYellow), "Moving schlong bones: %d/6", g_built.gens);
				Tip("Schlong Physics Swapper needs all 6 (Genitals01-06) moving, otherwise 'SMP not proven 5/6' / SPS-022.");
				SameLine();
			}
			TextDisabled("| base: %s | changed %d bones, %d joints, %d collision shapes", g_built.baseName.c_str(), g_built.bones, g_built.constraints, g_built.shapes);
			for (auto& w : g_built.warnings) {
				Wrapped(kYellow, "! " + w);
			}
			if (TreeNode("Resulting values (what FSMP will get)")) {
				if (BeginTable("labbones", 5, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
					TableSetupColumn("Bone");
					TableSetupColumn("mass");
					TableSetupColumn("inertia");
					TableSetupColumn("gravity");
					TableSetupColumn("damping");
					TableHeadersRow();
					for (auto& b : g_built.info.dynamic) {
						if (!Util::IContains(b.name, "Genitals") && !Util::IContains(b.name, "Scrot")) {
							continue;
						}
						auto v = [&](const char* k, float def) {
							auto it = b.values.find(k);
							return it == b.values.end() ? def : it->second;
						};
						TableNextRow();
						TableNextColumn();
						TextS(b.name);
						TableNextColumn();
						TextS(Util::FormatFloat(v("mass", 0)));
						TableNextColumn();
						TextS(Util::FormatFloat(v("inertiaX", v("inertia", 0))));
						TableNextColumn();
						TextS(Util::FormatFloat(v("gravity", 1)));
						TableNextColumn();
						TextS(Util::FormatFloat(v("angularDamping", 0)));
					}
					EndTable();
				}
				if (BeginTable("labjoints", 6, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
					TableSetupColumn("Joint (bodyA -> bodyB)");
					TableSetupColumn("down / up X");
					TableSetupColumn("side Z");
					TableSetupColumn("stiffness X");
					TableSetupColumn("damping X");
					TableSetupColumn("rest X");
					TableHeadersRow();
					for (auto& c : g_built.info.constraints) {
						if (!Util::IContains(c.a, "Genitals") && !Util::IContains(c.a, "Scrot")) {
							continue;
						}
						auto v = [&](const char* k) {
							auto it = c.values.find(k);
							return it == c.values.end() ? 0.0f : it->second;
						};
						TableNextRow();
						TableNextColumn();
						TextS(c.a + " -> " + c.b);
						TableNextColumn();
						TextS(Util::FormatFloat(v("jointAngularLowerX")) + " / " + Util::FormatFloat(v("jointAngularUpperX")));
						TableNextColumn();
						TextS(Util::FormatFloat(v("jointAngularLowerZ")) + " / " + Util::FormatFloat(v("jointAngularUpperZ")));
						TableNextColumn();
						TextS(Util::FormatFloat(v("jointAngularStiffnessX")));
						TableNextColumn();
						TextS(Util::FormatFloat(v("jointAngularDampingX")));
						TableNextColumn();
						TextS(Util::FormatFloat(v("jointAngularRestX")));
					}
					EndTable();
				}
				TreePop();
			}
		}

		void __stdcall RenderLab()
		{
			NBCPP_TRY_BEGIN
			if (!UI::AdvancedPage("SMP Editor: tune one SMP physics file (for example the soft schlong) live on your character and bake it.")) {
				return;
			}
			if (!g_listsLoaded) {
				LoadLists();
			}
			auto& cfg = Config();
			if (!g_outLoaded) {
				g_outLoaded = true;
				std::snprintf(g_outFolder, sizeof(g_outFolder), "%s", cfg.outputFolder.c_str());
			}
			auto s = Lab::Get();
			bool ch = false;

			TextWrapped("Tune one SMP physics file (e.g. the soft schlong) live on your character, then Bake it so SPS and every NPC use it. "
						"NBCPP never changes the original file: live files go to NBCPP\\Live (MO2: Overwrite), baked files only into your own output folder.");
			if (!Env::FSMPLoaded()) {
				Wrapped(kRed, "Faster HDT-SMP not found - the SMP Editor needs it.");
			}
			Wrapped(Lab::LiveActive() ? kGreen : kGrey, "Live: " + Lab::LiveStatus());

			SeparatorText("File");
			{
				int prof = Lab::IsGT(s) ? 1 : 0;
				SetNextItemWidth(260.0f);
				if (Combo("What to tune", &prof, "Schlong (SOS / SPS)\0GT Softbody body\0")) {
					const bool gt = prof == 1;
					if (gt != Lab::IsGT(s)) {
						s.profile = gt ? "GT" : "Schlong";
						s.file = gt ? "softbodyFix.xml" : "MaleGenitalsSoft.xml";
						s.base.clear();
						s.groups.clear();
						for (auto& g : Lab::GroupsFor(s)) {
							s.groups[g] = {};
						}
						s.expert.clear();
						ch = true;
						g_fileChoices = Lab::FileChoices(s);
						if (gt && !GT::Installed()) {
							g_labMsg = "GT Softbody is not active - its files may be missing.";
						}
					}
				}
				Tip("Schlong: SKSE\\Plugins\\hdtSkinnedMeshConfigs (MaleGenitals*.xml).\nGT Softbody body: meshes\\actors\\character\\character assets (softbody*.xml, softbodyUFix.xml = Ultra).");
			}
			SetNextItemWidth(260.0f);
			if (BeginCombo("Physics file", s.file.c_str())) {
				for (auto& f : g_fileChoices) {
					if (Selectable(f.c_str(), Util::IEquals(f, s.file))) {
						s.file = f;
						ch = true;
					}
				}
				EndCombo();
			}
			Tip("The SMP xml in SKSE\\Plugins\\hdtSkinnedMeshConfigs to tune. SPS soft = MaleGenitalsSoft.xml.");
			SameLine();
			if (SmallButton("Refresh lists")) {
				LoadLists();
			}
			SetNextItemWidth(260.0f);
			const std::string baseLabel = s.base.empty() ? "(the game's current file)" : s.base;
			if (BeginCombo("Start from", baseLabel.c_str())) {
				if (Selectable("(the game's current file)", s.base.empty())) {
					s.base.clear();
					ch = true;
				}
				for (auto& b : g_bases) {
					if (Selectable(b.c_str(), b == s.base)) {
						s.base = b;
						ch = true;
					}
				}
				EndCombo();
			}
			Tip("Base the tuning starts from. NBCPP_Schlong_Stable_6of6.xml = stable GT-style file with all 6 bones moving (no trembling).\n"
				"Files in Data\\SKSE\\Plugins\\NBCPP\\SmpBases.");
			SameLine();
			if (SmallButton("Save game file as base")) {
				auto n = Lab::SaveGameFileAsBase(s.file, Lab::IsGT(s));
				g_labMsg = n.empty() ? "Not saved (not found as loose file, or it is an NBCPP file) - see log." : "Saved as base: " + n;
				g_bases = Lab::Bases();
			}
			ch |= Checkbox("Invert up / down", &s.invertUpDown);
			Tip("Use this when 'Max angle up' changes the downward movement on your mesh.");
			if (!Lab::IsGT(s)) {
				SameLine();
				ch |= Checkbox("Bake both names (MaleGenitals + MaleGenitalsSoft)", &s.bakeBoth);
				Tip("SPS and meshes use both names for the soft state. On = the same tuned physics under both names.");
			}

			SeparatorText("Movement");
			for (auto& g : Lab::GroupsFor(s)) {
				ch |= RenderGroup(g, s.groups[g]);
			}

			SeparatorText("Collision");
			if (Lab::IsGT(s)) {
				ch |= Checkbox("Body does not collide with the schlong", &s.gtIgnoreSchlong);
				Tip("Adds no-collide 'Genitals' to the GT body shapes (breasts, vagina, butt, belly). Off = they push each other (more realistic, can jitter).");
				ch |= Checkbox("Collision off (test)", &s.collisionOff);
				Tip("Switches the GT body collision shapes off - to test whether collision causes a problem.");
			}
			if (!Lab::IsGT(s)) {
			ch |= Checkbox("Do not collide with own body parts", &s.noSelfCollision);
			Tip("Adds no-collide tags to the schlong's collision shape, so it does not bump into the listed tags.");
			if (s.noSelfCollision) {
				SameLine();
				SetNextItemWidth(260.0f);
				std::string joined;
				for (auto& t : s.selfTags) {
					joined += (joined.empty() ? "" : ", ") + t;
				}
				static bool editing = false;
				if (!editing && joined != g_tags) {
					std::snprintf(g_tags, sizeof(g_tags), "%s", joined.c_str());
				}
				if (InputText("tags", g_tags, sizeof(g_tags))) {
					s.selfTags = Util::SplitList(g_tags);
					ch = true;
				}
				editing = IsItemActive();
			}
			ch |= Checkbox("Collision off (test)", &s.collisionOff);
			Tip("Switches the schlong's collision shapes off - to test whether collision causes a problem.");
			}

			if (TreeNode("Expert: exact values per bone")) {
				TextWrapped("Bone (or part of its name, * = every schlong bone) . parameter [@part of the joint's bodyB] = value. "
							"Values: 0.5 = exactly, x1.2 = times, +=0.1 = plus. Example: NPC Genitals03 . jointAngularStiffness@Lag = x0.5");
				std::string removeBone, removeParam;
				for (auto& [bone, params] : s.expert) {
					for (auto& [p, n] : params) {
						PushID((bone + "." + p).c_str());
						if (SmallButton("x")) {
							removeBone = bone;
							removeParam = p;
						}
						SameLine();
						TextS(bone + " . " + p + " = " + Resolve::FormatNum(n));
						PopID();
					}
				}
				if (!removeBone.empty()) {
					s.expert[removeBone].erase(removeParam);
					if (s.expert[removeBone].empty()) {
						s.expert.erase(removeBone);
					}
					ch = true;
				}
				SetNextItemWidth(180.0f);
				InputText("##xb", g_xBone, sizeof(g_xBone));
				SameLine();
				SetNextItemWidth(220.0f);
				InputText("##xp", g_xParam, sizeof(g_xParam));
				SameLine();
				if (BeginCombo("##xpc", "", ImGuiComboFlags_NoPreview)) {
					static const std::vector<std::string> joint{ "jointAngularLowerX", "jointAngularUpperX", "jointAngularLowerZ", "jointAngularUpperZ",
						"jointAngularStiffness", "jointAngularStiffness@Lag", "jointAngularDamping", "jointAngularRestX", "jointLinearLower", "jointLinearUpper" };
					for (auto& p : SmpXml::BoneParams()) {
						if (Selectable(p.c_str())) {
							std::snprintf(g_xParam, sizeof(g_xParam), "%s", p.c_str());
						}
					}
					for (auto& p : joint) {
						if (Selectable(p.c_str())) {
							std::snprintf(g_xParam, sizeof(g_xParam), "%s", p.c_str());
						}
					}
					EndCombo();
				}
				SameLine();
				SetNextItemWidth(80.0f);
				InputText("##xv", g_xValue, sizeof(g_xValue));
				SameLine();
				if (Button("Add")) {
					Num n;
					const auto bone = Util::Trim(g_xBone), param = Util::Trim(g_xParam);
					if (bone.empty() || param.empty() || !Resolve::ParseNum(Util::Trim(g_xValue), n)) {
						g_labMsg = "Expert: enter bone, parameter and a value like 0.5, x1.2 or +=0.1.";
					} else {
						s.expert[bone][param] = n;
						ch = true;
					}
				}
				TreePop();
			}

			if (ch) {
				Lab::Set(s);
				if (Lab::LiveActive()) {
					Lab::ApplyLive(0.8f);  // re-applied 0.8 s after the last change (visible when the menu is closed)
				}
			}
			const auto sig = Lab::Signature(s);
			if (sig != g_lastSig) {
				g_lastSig = sig;
				g_built = Lab::Build(s);
			}

			SeparatorText("Result");
			RenderBuiltInfo();

			SeparatorText("Use it");
			if (Button(Lab::LiveActive() ? "Apply live again" : "Apply live (my character)")) {
				g_labMsg = Lab::ApplyLive();
			}
			Tip("Puts the tuned file on your character only (temporary file in NBCPP\\Live). Close the menu to see it.\n"
				"While live, every change is re-applied automatically. If SPS keeps switching it back, use Bake.");
			SameLine();
			BeginDisabled(!Lab::LiveActive());
			if (Button("Stop live")) {
				g_labMsg = Lab::StopLive();
			}
			EndDisabled();
			SameLine();
			BeginDisabled(!g_outProblem.empty());
			if (Button("Bake for everybody")) {
				g_labMsg = Lab::Bake();
				LoadLists();
			}
			EndDisabled();
			Tip("Writes the tuned file into your output folder (empty MO2 mod at the bottom of the list). Restart the game.\n"
				"SPS and every NPC then use it. The original file is never changed.");
			SameLine();
			if (Button("Remove baked files")) {
				g_labMsg = Lab::RemoveBaked();
				LoadLists();
			}

			SetNextItemWidth(420.0f);
			InputTextWithHint("##out", "S:\\MO2portable\\mods\\NBCPP Output", g_outFolder, sizeof(g_outFolder));
			SameLine();
			if (Button("Save output folder")) {
				cfg.outputFolder = Util::Trim(g_outFolder);
				std::string msg;
				SaveUserSettings(msg);
				g_outProblem = Lab::OutputFolderProblem();
				g_labMsg = g_outProblem.empty() ? "Output folder saved and usable." : msg;
			}
			Tip("Full path of an EMPTY mod folder. MO2: create empty mod 'NBCPP Output', drag it to the bottom of the left list,\n"
				"right-click > Open in Explorer, copy the address bar and paste it here.");
			if (!g_outProblem.empty()) {
				Wrapped(kYellow, g_outProblem);
			}
			for (auto& l : g_bakeStatus) {
				Wrapped(Util::IContains(l, "NOT WINNING") ? kRed : Util::IContains(l, "ACTIVE") ? kGreen : kYellow, "Baked: " + l);
			}

			SetNextItemWidth(200.0f);
			InputTextWithHint("##labsave", "name", g_saveName, sizeof(g_saveName));
			SameLine();
			if (Button("Save settings")) {
				Lab::SaveAs(g_saveName, g_labMsg);
			}
			SameLine();
			SetNextItemWidth(200.0f);
			if (BeginCombo("Load settings", "choose...")) {
				for (auto& n : Lab::SavedNames()) {
					if (Selectable(n.c_str())) {
						Lab::Load(n, g_labMsg);
						g_lastSig.clear();
					}
				}
				EndCombo();
			}
			bool setCh = Checkbox("Keep live after loading a save", &cfg.labKeepLive);
			SameLine();
			setCh |= Checkbox("Watchdog: put live back when SPS switches", &cfg.labWatchdog);
			if (setCh) {
				std::string msg;
				SaveUserSettings(msg);
			}

			if (TreeNode("Physics files on my character")) {
				if (SmallButton("Refresh (close the menu briefly)")) {
					Lab::RefreshPlayerFiles();
				}
				auto files = Lab::PlayerFiles();
				if (files.empty()) {
					TextDisabled("(none known yet - press Refresh, close the menu and open it again)");
				}
				for (auto& f : files) {
					BulletText("%s", f.c_str());
				}
				TreePop();
			}
			if (!g_labMsg.empty()) {
				Wrapped(kYellow, g_labMsg);
			}
			NBCPP_TRY_END("UI SMP Editor")
		}

		// ------------------------------------------------------------ Troubleshoot
		std::string g_diagMsg;
		bool g_checked{ false };
		std::vector<Diag::FileCheck> g_files;
		Diag::FsmpConfig g_fsmp;
		std::vector<Diag::Finding> g_setup;

		void RunChecks()
		{
			g_checked = true;
			g_files = Diag::CheckSmpFiles();
			g_fsmp = Diag::ReadFsmpConfig();
			std::lock_guard g(Store::Get().lock);
			g_setup = Diag::CheckSetup();
		}

		void __stdcall RenderTroubleshoot()
		{
			NBCPP_TRY_BEGIN
			if (!g_checked) {
				RunChecks();
			}
			RenderNotificationsSection();
			const bool adv = UI::AdvancedOn();
			if (adv) {
				SeparatorText("Trembling / twitching meter (your character)");
				TextWrapped("Stand still with the schlong visible, start a test and close the menu. The meter records the bones every frame: "
							"trembling = moving back and forth every frame. The A/B test switches the schlong's SMP off halfway to see who causes it.");
				BeginDisabled(Diag::JitterRunning());
				if (Button("Measure trembling (5 s)")) {
					g_diagMsg = Diag::StartJitter(false);
				}
				SameLine();
				if (Button("A/B test: with and without SMP (10 s)")) {
					g_diagMsg = Diag::StartJitter(true);
				}
				EndDisabled();
				SameLine();
				BeginDisabled(!Diag::JitterRunning());
				if (Button("Stop")) {
					Diag::StopJitter();
				}
				EndDisabled();
				Wrapped(Diag::JitterRunning() ? kYellow : kGrey, Diag::JitterProgress());
				auto j = Diag::LastJitter();
				if (j.valid) {
					Wrapped(std::any_of(j.phases.begin(), j.phases.end(), [](const Diag::JitterPhase& p) { return p.jitter; }) ? kYellow : kGreen, j.verdict);
					for (auto& p : j.phases) {
						PushID(p.label.c_str());
						TextS(std::format("{}: {:.0f} FPS, {} hitch(es) over 100 ms, worst frame {:.0f} ms{}", p.label, p.fps, p.hitches, p.worstMs, p.jitter ? "  - TREMBLING" : ""));
						if (BeginTable("jit", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg)) {
							TableSetupColumn("Bone");
							TableSetupColumn("turn-arounds");
							TableSetupColumn("move / frame");
							TableSetupColumn("range");
							TableHeadersRow();
							for (auto& b : p.bones) {
								TableNextRow();
								TableNextColumn();
								TextS(b.bone);
								TableNextColumn();
								TextColored(b.reversals > 0.4f && b.step > 0.02f ? kYellow : kGreen, "%.0f%%", b.reversals * 100.0f);
								TableNextColumn();
								TextS(std::format("{:.3f}", b.step));
								TableNextColumn();
								TextS(std::format("{:.2f}", b.range));
							}
							EndTable();
						}
						PopID();
					}
					TextDisabled("turn-arounds: share of movements that reverse the next frame. Smooth swinging ~0-20%%, trembling 40%%+.");
				}

				SeparatorText("Schlong physics files the game uses");
				if (SmallButton("Check again")) {
					RunChecks();
				}
				for (auto& c : g_files) {
					PushID(c.name.c_str());
					if (!c.found) {
						TextDisabled("%s: not found as loose file", c.name.c_str());
						PopID();
						continue;
					}
					const bool bad = std::any_of(c.findings.begin(), c.findings.end(), [](const Diag::Finding& f) { return f.level >= Diag::Level::Warn; });
					if (TreeNode(std::format("{}  -  {}  -  {}/6 bones move{}###f", c.name, c.fingerprint, c.gens, bad ? "  (!)" : "").c_str())) {
						for (auto& f : c.findings) {
							ShowFinding(f);
						}
						TreePop();
					}
					PopID();
				}
				TextDisabled("With MO2 this is the winning file (lowest mod in the list). The SMP Editor can make a fixed copy.");

				SeparatorText("FSMP settings");
				for (auto& f : g_fsmp.findings) {
					ShowFinding(f);
				}
				if (TreeNode(std::format("Values ({} config file(s))", g_fsmp.files.size()).c_str())) {
					for (auto& [k, v] : g_fsmp.values) {
						BulletText("%s = %s", k.c_str(), v.c_str());
					}
					TreePop();
				}
			}
			SeparatorText("Setup checks");
			for (auto& f : g_setup) {
				ShowFinding(f);
			}

			if (adv) {
				SeparatorText("Shape mode / GT / OStim");
				Wrapped(kGrey, Shape::Status());
				for (auto& b : Shape::Bodies()) {
					Wrapped(b.status.rfind("ok", 0) == 0 ? kGrey : kYellow, "Body " + b.file + ": " + b.status);
				}
				for (auto& f : GT::Checks()) {
					ShowFinding(f);
				}
				{
					std::string why;
					if (Scenes::OStimInstalled()) {
						Wrapped(kGrey, std::format("OStim: integration {} | 3BA SMP switch {} | {}", Scenes::Get().enabled ? "on" : "off",
											Scenes::SmpSwitchAvailable(&why) ? "available" : "not available (" + why + ")", Scenes::LastStatus()));
					} else {
						Wrapped(kGrey, "OStim not installed - scene integration off.");
					}
				}
			} else {
				UI::AdvancedHint("trembling meter, schlong / FSMP files, Shape / GT / OStim status");
			}
			SeparatorText("Report");
			if (Button("Write Diagnose.txt")) {
				std::lock_guard g(Store::Get().lock);
				g_diagMsg = Diag::WriteDiagnose();
			}
			Tip("Everything on this page + SMP Editor state in Data\\SKSE\\Plugins\\NBCPP\\Diagnose.txt (MO2: Overwrite).");
			if (!g_diagMsg.empty()) {
				Wrapped(kYellow, g_diagMsg);
			}
			NBCPP_TRY_END("UI Troubleshoot")
		}
	}

	void RegisterLab()
	{
		AddPage("lab", RenderLab);
		AddPage("troubleshoot", RenderTroubleshoot);
	}
}
