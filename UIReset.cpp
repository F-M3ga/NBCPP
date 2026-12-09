// SKSE Menu Framework page "(Auto) Reset Physics".
#include "UI.h"
#include "Config.h"
#include "Distribute.h"
#include "Integrations.h"
#include "Log.h"
#include "Papyrus.h"
#include "Reset.h"
#include "Util.h"

#include "SKSEMenuFramework.h"

namespace NBCPP::UI
{
	namespace
	{
		using namespace ImGuiMCP;

		const ImVec4 kYellow{ 1.0f, 0.8f, 0.2f, 1.0f };
		const ImVec4 kGreen{ 0.45f, 1.0f, 0.45f, 1.0f };
		const ImVec4 kGrey{ 0.6f, 0.6f, 0.6f, 1.0f };

		std::mutex g_msgLock;
		std::string g_msg;   // last manual reset / test (written on the main thread)
		std::string g_test;  // guard test result

		void SetMsg(std::string& a_dst, const std::string& a_text)
		{
			std::lock_guard l(g_msgLock);
			a_dst = a_text;
		}

		std::string GetMsg(const std::string& a_src)
		{
			std::lock_guard l(g_msgLock);
			return a_src;
		}

		void Tip(const char* a_text)
		{
			if (a_text && *a_text && IsItemHovered()) {
				SetTooltip("%s", a_text);
			}
		}

		void Wrapped(const ImVec4& c, const std::string& s)
		{
			PushStyleColor(ImGuiCol_Text, c);
			TextWrapped("%s", s.c_str());
			PopStyleColor();
		}

		template <class E>
		bool EnumCombo(const char* a_label, E& a_value, int a_count, const char* (*a_name)(E), float a_width)
		{
			bool ch = false;
			SetNextItemWidth(a_width);
			if (BeginCombo(a_label, a_name(a_value))) {
				for (int i = 0; i < a_count; ++i) {
					const auto v = static_cast<E>(i);
					if (Selectable(a_name(v), v == a_value)) {
						a_value = v;
						ch = true;
					}
				}
				EndCombo();
			}
			return ch;
		}

		const char* WhoAuto(Reset::Who w) { return Reset::WhoName(w, false); }
		const char* WhoManual(Reset::Who w) { return Reset::WhoName(w, true); }

		void __stdcall RenderReset()
		{
			NBCPP_TRY_BEGIN
			auto s = Reset::Get();
			bool ch = false;
			TextWrapped("NBCPP's own physics reset: a fresh SMP simulation and / or fresh CBPC settings. By hand, after game events, or when the guard sees "
						"physics that went wrong. It does not need GT Softbody or its key.");
			Wrapped(kGrey, "Last: " + Reset::Status());
			if (const float left = Reset::PausedSecondsLeft(); left > 0.0f) {
				Wrapped(kYellow, std::format("Automatic resets are paused for {:.0f} more minute(s) - too many in a short time (something keeps breaking the physics).", std::ceil(left / 60.0f)));
				SameLine();
				if (Button("Resume now")) {
					Reset::Resume();
				}
			}

			// ---------------------------------------------------------------- manual
			SeparatorText("Manual reset");
			if (Button("Reset physics now")) {
				Scheduler::Schedule("ui:reset", 0.0f, []() { SetMsg(g_msg, Reset::ResetManual() + " (runs when you close the menu)"); });
			}
			Tip("Uses the choices below. The same as the hotkey.");
			SameLine();
			if (Button("Reset: everyone nearby")) {
				Scheduler::Schedule("ui:reset", 0.0f, []() {
					const auto cur = Reset::Get();
					SetMsg(g_msg, Reset::ResetNow(Reset::Who::Nearby, cur.manualWhat, cur.schlongToo, "manual (everyone nearby)") + " (runs when you close the menu)");
				});
			}
			if (const auto m = GetMsg(g_msg); !m.empty()) {
				Wrapped(kGreen, m);
			}
			ch |= EnumCombo("Who##man", s.manualWho, static_cast<int>(Reset::Who::kCount), WhoManual, 330.0f);
			Tip("Target = the character selected in the console, else the one right in front of you, else you.");
			ch |= EnumCombo("What##man", s.manualWhat, static_cast<int>(Reset::What::kCount), Reset::WhatName, 160.0f);
			Tip("SMP = reload the character's physics files in FSMP (hair, clothes, SMP bodies).\nCBPC = CBPC reads the character's settings again.\nSMP + CBPC = both (recommended).");
			ch |= Checkbox("Schlong physics too", &s.schlongToo);
			Tip("Off (recommended): with Schlong Physics Swapper installed, files that move schlong bones are never reloaded -\n"
				"SPS switches those itself and a reload in the middle makes it fight ('SMP resumed ownership').\n"
				"Without SPS this changes nothing.");
			{
				int k = static_cast<int>(s.hotkey);
				SetNextItemWidth(220.0f);
				if (InputInt("Hotkey", &k, 1, 10)) {
					s.hotkey = static_cast<std::uint32_t>(std::clamp(k, 0, 511));
					ch = true;
				}
				Tip("DirectX scan code, 0 = off. e.g. 74 = Num -, 78 = Num +, 199 = Home, 207 = End.\nPick a key no other mod uses (GT Softbody's reset is a separate key).");
				SameLine();
				TextDisabled("%s", KeyNameOf(s.hotkey).c_str());
				const auto gt = GT::Get();
				if (s.hotkey != 0 && (s.hotkey == Config().disableHotkey || s.hotkey == Distribute::Hotkey() || (gt.enabled && (s.hotkey == gt.ultraPlayerKey || s.hotkey == gt.ultraTargetKey || s.hotkey == gt.resetKey)))) {
					Wrapped(kYellow, "This key is also used by another NBCPP hotkey - the reset wins, the other one does nothing. Pick another key.");
				}
			}

			// ---------------------------------------------------------------- events
			SeparatorText("Automatic resets after events");
			ch |= Checkbox("Use automatic resets", &s.autoEnabled);
			Tip("Master switch for the events and the guard below. The manual reset always works.");
			BeginDisabled(!s.autoEnabled);
			const bool adv = AdvancedOn();
			if (BeginTable("##resetev", adv ? 5 : 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit)) {
				TableSetupColumn("On", ImGuiTableColumnFlags_WidthFixed, 30.0f);
				TableSetupColumn("Event", ImGuiTableColumnFlags_WidthFixed, adv ? 330.0f : 460.0f);
				if (adv) {
					TableSetupColumn("Who", ImGuiTableColumnFlags_WidthFixed, 250.0f);
					TableSetupColumn("Delay (s)", ImGuiTableColumnFlags_WidthFixed, 130.0f);
					TableSetupColumn("What", ImGuiTableColumnFlags_WidthFixed, 130.0f);
				}
				TableHeadersRow();
				for (int i = 0; i < Reset::kEventCount; ++i) {
					auto& e = s.events[i];
					const auto ev = static_cast<Reset::Event>(i);
					PushID(i);
					TableNextRow();
					TableNextColumn();
					ch |= Checkbox("##on", &e.on);
					TableNextColumn();
					TextUnformatted(Reset::EventName(ev));
					Tip(Reset::EventHelp(ev));
					if (adv) {
						TableNextColumn();
						ch |= EnumCombo("##who", e.who, static_cast<int>(Reset::Who::kCount), WhoAuto, 240.0f);
						TableNextColumn();
						SetNextItemWidth(120.0f);
						ch |= SliderFloat("##delay", &e.delay, 0.0f, 30.0f, "%.1f");
						TableNextColumn();
						ch |= EnumCombo("##what", e.what, static_cast<int>(Reset::What::kCount), Reset::WhatName, 120.0f);
					}
					PopID();
				}
				EndTable();
			}
			AdvancedHint("who, delay and SMP / CBPC per event");

			// ---------------------------------------------------------------- guard
			SeparatorText("Guard: reset when physics looks wrong (you + followers)");
			ch |= Checkbox("Bones flew away / broke (blowout)", &s.guardBlowout);
			Tip("A breast, butt or belly bone is much further from the body than possible, or its position is broken (NaN).\nSafe: this never happens with working physics.");
			ch |= Checkbox("Shaking (jitter)", &s.guardJitter);
			Tip("Fast back-and-forth movement while the character stands still (collision fights, bad SMP files).\nOff by default: strong idle animations can look like this.");
			ch |= Checkbox("Stuck out of place", &s.guardStuck);
			Tip("A bone stays far from its normal place for a long time while standing still (caught in collision).\nOff by default: the normal place is learned while you play.");
			ch |= Checkbox("Also watch followers", &s.guardFollowers);
			TextDisabled("In OStim scenes only blowouts count. Characters NBCPP ignores in scenes are never touched.");
			if (Button("Test: show what the guard measures")) {
				Scheduler::Schedule("ui:resettest", 0.0f, []() { SetMsg(g_test, Reset::GuardTest()); });
			}
			Tip("Distances (game units) of the physics bones of you and the target to the body. 'normal' is learned while you play.");
			if (const auto t = GetMsg(g_test); !t.empty()) {
				Wrapped(kGrey, t);
			}
			if (adv && TreeNode("Guard settings")) {
				ch |= EnumCombo("Reset what##guard", s.guardWhat, static_cast<int>(Reset::What::kCount), Reset::WhatName, 160.0f);
				SetNextItemWidth(260.0f);
				ch |= SliderFloat("Blowout distance", &s.blowoutDistance, 20.0f, 200.0f, "%.0f");
				Tip("Normal breast / butt bones are about 10-25 units from the body.");
				SetNextItemWidth(260.0f);
				ch |= SliderFloat("Shake size", &s.jitterAmount, 0.5f, 10.0f, "%.1f");
				SetNextItemWidth(260.0f);
				ch |= SliderInt("Shakes in 3 s", &s.jitterCount, 3, 12);
				SetNextItemWidth(260.0f);
				ch |= SliderFloat("Stuck distance", &s.stuckDistance, 2.0f, 50.0f, "%.0f");
				SetNextItemWidth(260.0f);
				ch |= SliderFloat("Stuck seconds", &s.stuckSeconds, 2.0f, 60.0f, "%.0f");
				TreePop();
			}
			EndDisabled();

			// ---------------------------------------------------------------- safety
			SeparatorText("Safety");
			TextWrapped("%s", std::format("Automatic resets: at most once per {:.0f} s per character, at most {} in {:.0f} s - then they pause {:.0f} minutes (with a message). "
										  "Never for characters NBCPP ignores in OStim scenes. Every reset is written to NBCPP.log.",
								  s.minGapSeconds, s.maxPerWindow, s.windowSeconds, s.pauseMinutes)
								  .c_str());
			if (adv && TreeNode("Safety settings")) {
				SetNextItemWidth(260.0f);
				ch |= SliderFloat("Seconds per character", &s.minGapSeconds, 5.0f, 120.0f, "%.0f");
				SetNextItemWidth(260.0f);
				ch |= SliderInt("Max resets in window", &s.maxPerWindow, 1, 10);
				SetNextItemWidth(260.0f);
				ch |= SliderFloat("Window seconds", &s.windowSeconds, 30.0f, 600.0f, "%.0f");
				SetNextItemWidth(260.0f);
				ch |= SliderFloat("Pause minutes", &s.pauseMinutes, 1.0f, 60.0f, "%.0f");
				TreePop();
			}
			ch |= Checkbox("Message on screen for event resets", &s.notifyAuto);
			SameLine();
			ch |= Checkbox("Message on screen for guard resets", &s.notifyGuard);

			// ---------------------------------------------------------------- history
			SeparatorText("Recent resets");
			const auto hist = Reset::History();
			if (hist.empty()) {
				TextDisabled("None yet this session.");
			}
			int shown = 0;
			for (auto it = hist.rbegin(); it != hist.rend() && shown < 15; ++it, ++shown) {
				TextWrapped("%s  %s", it->time.c_str(), it->text.c_str());
			}
			if (ch) {
				Reset::Set(s);
			}
			NBCPP_TRY_END("UI Reset")
		}
	}

	void RegisterReset()
	{
		AddPage("reset", RenderReset);
	}
}
