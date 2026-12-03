#include "Commands.h"
#include "Apply.h"
#include "Config.h"
#include "Data.h"
#include "Diag.h"
#include "Lab.h"
#include "Game.h"
#include "Inspect.h"
#include "Log.h"
#include "SMP.h"
#include "Util.h"

namespace NBCPP::Commands
{
	namespace
	{
		// Rarely used vanilla debug commands. The first one that exists is taken over by "nbcpp".
		constexpr std::array kCandidates{ "ShowRenderPasses", "TestSeenData", "DumpNiUpdates" };

		RE::Actor* Target()
		{
			if (auto ref = RE::Console::GetSelectedRef()) {
				if (auto a = ref->As<RE::Actor>()) {
					return a;
				}
			}
			return RE::PlayerCharacter::GetSingleton();
		}

		const char* Help()
		{
			return "NBCPP console commands (target = selected NPC, or you):\n"
				   "  nbcpp status                 - state, files, errors\n"
				   "  nbcpp on | off               - NBCPP on / off (off = your normal physics)\n"
				   "  nbcpp apply                  - write files and reload CBPC / SMP\n"
				   "  nbcpp reload                 - re-read presets, rules, NPC list and settings, then apply\n"
				   "  nbcpp who                    - presets of the target and where they come from\n"
				   "  nbcpp set <Region> <Preset>  - assign a preset to the target (e.g. nbcpp set Breasts Big)\n"
				   "  nbcpp clear [Region]         - remove the target's assignment (all regions or one)\n"
				   "  nbcpp presets <Region>       - list presets of a region\n"
				   "  nbcpp test <Region> [cbpc|smp|both] - switch that region's physics off for 6 seconds\n"
				   "  nbcpp jitter [ab]            - measure schlong trembling on you (ab = also with SMP off), close the console\n"
				   "  nbcpp lab apply|stop|bake|status - SMP Lab: live on you / stop / bake into the output folder\n"
				   "  nbcpp diag                   - write NBCPP\\Diagnose.txt (troubleshooting report)";
		}

		bool Execute(const RE::SCRIPT_PARAMETER*, RE::SCRIPT_FUNCTION::ScriptData*, RE::TESObjectREFR*, RE::TESObjectREFR*, RE::Script* a_script, RE::ScriptLocals*, double&, std::uint32_t&)
		{
			NBCPP_TRY_BEGIN
			std::string line = a_script ? std::string(a_script->GetCommand()) : std::string{};
			// drop the command word itself
			auto sp = line.find_first_of(" \t");
			line = sp == std::string::npos ? std::string{} : Util::Trim(line.substr(sp + 1));
			auto out = Run(line);
			if (auto console = RE::ConsoleLog::GetSingleton()) {
				for (auto& l : Util::SplitList(out, '\n')) {
					console->Print("%s", l.c_str());
				}
			}
			NBCPP_TRY_END("console command")
			return true;
		}

		class HotkeySink : public RE::BSTEventSink<RE::InputEvent*>
		{
		public:
			static HotkeySink* Get()
			{
				static HotkeySink s;
				return &s;
			}

			RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* a_event, RE::BSTEventSource<RE::InputEvent*>*) override
			{
				const auto key = Config().disableHotkey;
				if (key == 0 || !a_event) {
					return RE::BSEventNotifyControl::kContinue;
				}
				NBCPP_TRY_BEGIN
				for (auto e = *a_event; e; e = e->next) {
					if (e->GetEventType() != RE::INPUT_EVENT_TYPE::kButton || e->GetDevice() != RE::INPUT_DEVICE::kKeyboard) {
						continue;
					}
					auto btn = e->AsButtonEvent();
					if (!btn || !btn->IsDown() || btn->GetIDCode() != key) {
						continue;
					}
					auto ui = RE::UI::GetSingleton();
					if (ui && (ui->IsMenuOpen(RE::Console::MENU_NAME) || ui->GameIsPaused())) {
						continue;  // typing / in menus
					}
					Apply::ToggleEnabled();
				}
				NBCPP_TRY_END("hotkey")
				return RE::BSEventNotifyControl::kContinue;
			}
		};
	}

	void Install()
	{
		for (const char* name : kCandidates) {
			auto cmd = RE::SCRIPT_FUNCTION::LocateConsoleCommand(name);
			if (!cmd) {
				continue;
			}
			static RE::SCRIPT_PARAMETER params[] = {
				{ "Text", RE::SCRIPT_PARAM_TYPE::kChar, true },
				{ "Text", RE::SCRIPT_PARAM_TYPE::kChar, true },
				{ "Text", RE::SCRIPT_PARAM_TYPE::kChar, true },
				{ "Text", RE::SCRIPT_PARAM_TYPE::kChar, true },
			};
			cmd->functionName = "NBCPP";
			cmd->shortName = "nbcpp";
			cmd->helpString = "NBCPP - type 'nbcpp help'";
			cmd->referenceFunction = false;
			cmd->SetParameters(params);
			cmd->executeFunction = &Execute;
			cmd->conditionFunction = nullptr;
			Log::Info(std::format("Console command 'nbcpp' installed (replaces the unused debug command {})", name));
			return;
		}
		Log::Issue(Log::Code::E020_ConsoleCommand, "no free console command found - 'nbcpp' console commands are not available (the menu still works)");
	}

	void InstallHotkey()
	{
		if (auto input = RE::BSInputDeviceManager::GetSingleton()) {
			input->AddEventSink(HotkeySink::Get());
		}
	}

	std::string Run(const std::string& a_line)
	{
		auto words = Util::SplitWs(a_line);
		if (words.empty() || Util::IEquals(words[0], "help")) {
			return Help();
		}
		const auto cmd = Util::Lower(words[0]);
		auto& store = Store::Get();

		if (cmd == "jitter" && words.size() > 1 && Util::IEquals(words[1], "result")) {
			auto j = Diag::LastJitter();
			return j.valid ? j.verdict : Diag::JitterProgress();
		}
		if (cmd == "jitter") {
			if (words.size() > 1 && Util::IEquals(words[1], "stop")) {
				Diag::StopJitter();
				return "Jitter meter stopped.";
			}
			return Diag::StartJitter(words.size() > 1 && Util::IEquals(words[1], "ab")) + " Result: NBCPP menu > Troubleshoot, or 'nbcpp jitter result'.";
		}
		if (cmd == "lab") {
			const auto sub = words.size() > 1 ? Util::Lower(words[1]) : std::string("status");
			if (sub == "apply") {
				return Lab::ApplyLive();
			}
			if (sub == "stop") {
				return Lab::StopLive();
			}
			if (sub == "bake") {
				return Lab::Bake();
			}
			std::string out = "SMP Lab: " + Lab::LiveStatus();
			for (auto& l : Lab::BakeStatus()) {
				out += "\nbaked: " + l;
			}
			return out;
		}
		if (cmd == "diag") {
			std::lock_guard g(store.lock);
			return Diag::WriteDiagnose();
		}
		if (cmd == "status") {
			const auto files = Apply::GeneratedFiles();
			return std::format("NBCPP {} | {} NPC(s) assigned, {} rule(s), {} preset(s) | {} generated file(s) | errors: {}\n{}\n{}\nLast: {}",
				Config().enabled ? "ON" : "OFF", store.npcs.size(), store.rules.size(), PresetLibrary::Get().Count(), files.size(),
				Log::ErrorCount(), Env::Describe(), SMP::LastStatus(), Apply::LastStatus());
		}
		if (cmd == "on" || cmd == "off") {
			return Apply::SetEnabled(cmd == "on");
		}
		if (cmd == "apply") {
			return Apply::ApplyAll();
		}
		if (cmd == "reload") {
			store.LoadAll();
			return Apply::ApplyAll(true);
		}

		auto actor = Target();
		const auto key = Game::KeyFor(actor);
		const auto name = Game::NameFor(actor);

		if (cmd == "who") {
			std::map<std::string, std::string> src;
			auto eff = EffectivePresets(actor, &src);
			std::string out = std::format("{} ({}):", name, key);
			if (eff.empty()) {
				out += " no NBCPP presets";
			}
			for (auto& [region, preset] : eff) {
				out += std::format("\n  {} = {}  ({})", region, preset, src[region]);
			}
			return out;
		}
		if (cmd == "presets") {
			if (words.size() < 2) {
				return "usage: nbcpp presets <Region>";
			}
			std::string out;
			auto region = Config().FindRegion(words[1]);
			if (!region) {
				return "unknown region " + words[1];
			}
			for (auto& n : PresetLibrary::Get().Names(region->name)) {
				out += (out.empty() ? "" : ", ") + n;
			}
			return out.empty() ? "no presets for region " + words[1] : out;
		}
		if (cmd == "set") {
			if (words.size() < 3) {
				return "usage: nbcpp set <Region> <Preset>";
			}
			std::lock_guard g(store.lock);
			auto region = Config().FindRegion(words[1]);
			if (!region) {
				return "unknown region " + words[1];
			}
			std::string preset;
			for (auto& n : PresetLibrary::Get().Names(region->name)) {
				if (Util::IEquals(n, words[2])) {
					preset = n;
				}
			}
			if (preset.empty()) {
				return std::format("no preset {} in region {} (nbcpp presets {})", words[2], region->name, region->name);
			}
			words[2] = preset;
			if (Store::IsRuntimeKey(key)) {
				Log::Issue(Log::Code::W112_RuleSkipped, name + " was spawned in game: the assignment only works in this save");
			}
			store.Assign(key, name, region->name, words[2]);
			Apply::Request(0.0f);
			return std::format("{}: {} = {} - applying", name, region->name, words[2]);
		}
		if (cmd == "clear") {
			std::lock_guard g(store.lock);
			if (words.size() >= 2) {
				auto region = Config().FindRegion(words[1]);
				if (!region) {
					return "unknown region " + words[1];
				}
				store.Assign(key, name, region->name, "");
			} else {
				store.Unmanage(key);
			}
			Apply::Request(0.0f);
			return name + ": assignment removed - applying";
		}
		if (cmd == "test") {
			if (words.size() < 2) {
				return "usage: nbcpp test <Region> [cbpc|smp|both]";
			}
			int what = 2;
			if (words.size() >= 3) {
				what = Util::IEquals(words[2], "cbpc") ? 0 : Util::IEquals(words[2], "smp") ? 1 : 2;
			}
			auto region = Config().FindRegion(words[1]);
			if (!region) {
				return "unknown region " + words[1];
			}
			Inspect::TestRegion(key, region->name, what, 6.0f);
			return "testing " + region->name + " on " + name + " for 6 seconds...";
		}
		return std::string("unknown command '") + words[0] + "'\n" + Help();
	}
}
