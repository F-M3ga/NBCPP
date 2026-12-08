#include "Notify.h"
#include "Backup.h"
#include "Config.h"
#include "Distribute.h"
#include "Game.h"
#include "Log.h"
#include "Papyrus.h"
#include "Util.h"

namespace NBCPP::Notify
{
	namespace
	{
		using Clock = std::chrono::steady_clock;
		const std::filesystem::path kNotifyIni = kRootDir / "Notify.ini";
		constexpr std::size_t kTypes = static_cast<std::size_t>(Type::kCount);
		const char* kKeys[kTypes] = { "Preset", "Shape", "Collision", "Culling", "Scene", "GT", "Reload", "Distribute", "Backup", "Error" };

		std::mutex g_lock;
		Settings g_cfg;
		std::deque<std::string> g_queue;   // waiting to be shown
		std::deque<std::string> g_recent;  // history for the menu
		Clock::time_point g_windowStart{};
		int g_shownInWindow{ 0 };
		int g_bundled{ 0 };
		std::atomic<bool> g_registered{ false };

		std::string Bool(bool b) { return b ? "true" : "false"; }

		std::string ToIni(const Settings& s)
		{
			std::ostringstream o;
			o << "; " << kUserMarker << " - NBCPP notifications (menu: Troubleshoot: Simple Info > Notifications). Survives updates.\n";
			o << "[Notify]\nEnabled = " << Bool(s.enabled) << "\nAudience = " << (s.audience == kPlayer ? "Player" : s.audience == kEveryone ? "Everyone" : "PlayerAndFollowers")
			  << "\nMaxPerWindow = " << s.maxPerWindow << "\nWindowSeconds = " << Util::FormatFloat(s.windowSeconds) << "\nLogOnly = " << Bool(s.logOnly)
			  << "\nShowSource = " << Bool(s.showSource) << "\nPresetDelay = " << Util::FormatFloat(s.presetDelay) << "\n\n[Types]\n";
			for (std::size_t i = 0; i < kTypes; ++i) {
				o << kKeys[i] << " = " << Bool(s.types[i]) << "\n";
			}
			return o.str();
		}

		Settings FromIni()
		{
			Settings s;
			bool opened = false;
			auto entries = Util::ParseIni(kNotifyIni, &opened);
			if (!opened) {
				return s;
			}
			auto f = [](const std::string& v, float d) {
				float x{};
				return Util::ParseFloat(Util::Trim(v), x) && std::isfinite(x) ? x : d;
			};
			for (auto& e : entries) {
				if (Util::IEquals(e.section, "Notify")) {
					if (Util::IEquals(e.key, "Enabled")) s.enabled = Util::ParseBool(e.value, false);
					else if (Util::IEquals(e.key, "Audience")) {
						const auto v = Util::Trim(e.value);
						s.audience = Util::IEquals(v, "Player") ? kPlayer : Util::IEquals(v, "Everyone") ? kEveryone : kPlayerFollowers;
					} else if (Util::IEquals(e.key, "MaxPerWindow")) s.maxPerWindow = std::clamp(static_cast<int>(f(e.value, 3)), 1, 20);
					else if (Util::IEquals(e.key, "WindowSeconds")) s.windowSeconds = std::clamp(f(e.value, 6), 1.0f, 60.0f);
					else if (Util::IEquals(e.key, "LogOnly")) s.logOnly = Util::ParseBool(e.value, false);
					else if (Util::IEquals(e.key, "ShowSource")) s.showSource = Util::ParseBool(e.value, true);
					else if (Util::IEquals(e.key, "PresetDelay")) s.presetDelay = std::clamp(f(e.value, 3), 0.5f, 30.0f);
				} else if (Util::IEquals(e.section, "Types")) {
					for (std::size_t i = 0; i < kTypes; ++i) {
						if (Util::IEquals(e.key, kKeys[i])) {
							s.types[i] = Util::ParseBool(e.value, s.types[i]);
						}
					}
				}
			}
			return s;
		}

		void SaveNow()
		{
			std::string text;
			{
				std::lock_guard l(g_lock);
				text = ToIni(g_cfg);
			}
			std::string err;
			if (!Util::IsOursOrMissing(kNotifyIni, kUserMarker)) {
				Log::Issue(Log::Code::E002_FileNotOwned, "NBCPP/Notify.ini has no NBCPP marker - not overwritten");
			} else if (!Util::WriteTextAtomic(kNotifyIni, text, err)) {
				Log::Issue(Log::Code::E003_WriteFailed, "Notify.ini: " + err);
			} else {
				Backup::Request(Backup::Trigger::Settings, "notification settings");
			}
		}

		void ShowOnScreen(const std::string& a_text)
		{
			auto args = RE::MakeFunctionArguments(RE::BSFixedString(a_text));
			Papyrus::Call("Debug", "Notification", args, [](const RE::BSScript::Variable&) {});
		}

		// main thread: shows what the rate limit allows, bundles the rest
		void Flush()
		{
			std::vector<std::string> show;
			int bundled = 0;
			bool reschedule = false;
			float window = 6.0f;
			{
				std::lock_guard l(g_lock);
				window = g_cfg.windowSeconds;
				const auto now = Clock::now();
				if (now - g_windowStart >= std::chrono::milliseconds(static_cast<int>(g_cfg.windowSeconds * 1000.0f))) {
					if (g_bundled > 0) {
						bundled = g_bundled;
						g_bundled = 0;
					}
					g_windowStart = now;
					g_shownInWindow = 0;
				}
				while (!g_queue.empty() && g_shownInWindow < g_cfg.maxPerWindow) {
					show.push_back(std::move(g_queue.front()));
					g_queue.pop_front();
					++g_shownInWindow;
				}
				if (!g_queue.empty()) {
					g_bundled += static_cast<int>(g_queue.size());
					g_queue.clear();
				}
				reschedule = g_bundled > 0;
			}
			if (bundled > 0) {
				ShowOnScreen(std::format("NBCPP: +{} more (see Troubleshoot: Simple Info > Notifications)", bundled));
			}
			for (auto& s : show) {
				ShowOnScreen(s);
			}
			if (reschedule) {
				Scheduler::Schedule("notify:flush", window, []() { Flush(); });
			}
		}

		bool AudienceOk(int a_audience, RE::Actor* a_actor)
		{
			if (!a_actor || a_audience == kEveryone) {
				return true;
			}
			if (a_actor == RE::PlayerCharacter::GetSingleton()) {
				return true;
			}
			return a_audience == kPlayerFollowers && a_actor->IsPlayerTeammate();
		}

		class LoadSink : public RE::BSTEventSink<RE::TESObjectLoadedEvent>
		{
		public:
			static LoadSink* Get()
			{
				static LoadSink s;
				return &s;
			}
			RE::BSEventNotifyControl ProcessEvent(const RE::TESObjectLoadedEvent* a_event, RE::BSTEventSource<RE::TESObjectLoadedEvent>*) override
			{
				NBCPP_TRY_BEGIN
				if (!a_event || !a_event->loaded || !Config().enabled) {
					return RE::BSEventNotifyControl::kContinue;
				}
				float delay = 3.0f;
				{
					std::lock_guard l(g_lock);
					if (!g_cfg.enabled || !g_cfg.types[static_cast<std::size_t>(Type::Preset)]) {
						return RE::BSEventNotifyControl::kContinue;
					}
					delay = g_cfg.presetDelay;
				}
				const auto id = a_event->formID;
				Scheduler::Schedule(std::format("notify:load:{:08X}", id), delay, [id]() {
					if (auto actor = RE::TESForm::LookupByID<RE::Actor>(id); actor && actor->Is3DLoaded()) {
						ReportPresets(actor);
					}
				});
				NBCPP_TRY_END("notify load event")
				return RE::BSEventNotifyControl::kContinue;
			}
		};
	}

	const char* TypeName(Type a_type)
	{
		switch (a_type) {
		case Type::Preset: return "Preset applied (+ source)";
		case Type::Shape: return "Shape step changed";
		case Type::Collision: return "Adaptive collision updated";
		case Type::Culling: return "Culling on / off";
		case Type::Scene: return "OStim scene action";
		case Type::GT: return "GT Ultra / GT preset";
		case Type::Reload: return "CBPC reload / SMP swap";
		case Type::Distribute: return "Quick distribute";
		case Type::Backup: return "Backup / restore";
		case Type::Error: return "Errors";
		default: return "?";
		}
	}

	const char* TypeHelp(Type a_type)
	{
		switch (a_type) {
		case Type::Preset: return "When a character loads: which preset each region got and why (NPC assignment, rule, Quick distribute, Shape).";
		case Type::Shape: return "Shape mode moved a character to another size step.";
		case Type::Collision: return "Body-fitted collision was rewritten (one CBPC reload).";
		case Type::Culling: return "Physics of a character were switched off / on because of distance (Performance tab).";
		case Type::Scene: return "OStim scene started / ended and what NBCPP changed for it.";
		case Type::GT: return "GT Softbody Ultra on / off and GT presets.";
		case Type::Reload: return "Every CBPC reload and SMP file swap. Can be a lot - for testing.";
		case Type::Distribute: return "Result of a Quick distribute run (N characters, M changed).";
		case Type::Backup: return "Backups made / restored.";
		case Type::Error: return "NBCPP errors (also in the log and Troubleshoot).";
		default: return "";
		}
	}

	Settings Get()
	{
		std::lock_guard l(g_lock);
		return g_cfg;
	}

	void Set(const Settings& a_settings)
	{
		{
			std::lock_guard l(g_lock);
			g_cfg = a_settings;
		}
		Scheduler::Schedule("notify:save", 1.0f, []() { SaveNow(); });
	}

	void Init()
	{
		NBCPP_TRY_BEGIN
		{
			auto s = FromIni();
			std::lock_guard l(g_lock);
			g_cfg = s;
		}
		if (!g_registered.exchange(true)) {
			if (auto holder = RE::ScriptEventSourceHolder::GetSingleton()) {
				holder->AddEventSink<RE::TESObjectLoadedEvent>(LoadSink::Get());
			}
			Log::SetIssueHook([](const std::string& a_code, const std::string& a_msg, bool a_error) {
				if (a_error) {
					SendGlobal(Type::Error, std::format("NBCPP {}: {}", a_code, a_msg.substr(0, 120)));
				}
			});
		}
		NBCPP_TRY_END("Notify::Init")
	}

	bool Wants(Type a_type, RE::Actor* a_actor)
	{
		std::lock_guard l(g_lock);
		const auto i = static_cast<std::size_t>(a_type);
		return g_cfg.enabled && i < kTypes && g_cfg.types[i] && AudienceOk(g_cfg.audience, a_actor);
	}

	void Send(Type a_type, RE::Actor* a_actor, const std::string& a_text)
	{
		const auto i = static_cast<std::size_t>(a_type);
		bool logOnly = false;
		{
			std::lock_guard l(g_lock);
			if (!g_cfg.enabled || i >= kTypes || !g_cfg.types[i] || !AudienceOk(g_cfg.audience, a_actor)) {
				return;
			}
			logOnly = g_cfg.logOnly;
			g_recent.push_back(a_text);
			while (g_recent.size() > 40) {
				g_recent.pop_front();
			}
			if (!logOnly) {
				g_queue.push_back(a_text);
				while (g_queue.size() > 200) {
					g_queue.pop_front();
					++g_bundled;
				}
			}
		}
		Log::Info("[notify] " + a_text);
		if (!logOnly) {
			Scheduler::Schedule("notify:flush", 0.0f, []() { Flush(); });
		}
	}

	void SendGlobal(Type a_type, const std::string& a_text)
	{
		Send(a_type, nullptr, a_text);
	}

	void ReportPresets(RE::Actor* a_actor, const std::string& a_reason)
	{
		if (!a_actor || !Wants(Type::Preset, a_actor)) {
			return;
		}
		const bool src = Get().showSource;
		auto eff = Distribute::EffectiveFor(a_actor);
		if (eff.empty()) {
			return;
		}
		std::string text = "NBCPP: " + Game::NameFor(a_actor);
		bool first = true;
		for (auto& [region, e] : eff) {
			text += std::format("{} {}: {}", first ? " -" : ",", region, e.preset);
			if (src && !e.source.empty()) {
				text += " (" + e.source + ")";
			}
			first = false;
		}
		if (!a_reason.empty()) {
			text += " [" + a_reason + "]";
		}
		Send(Type::Preset, a_actor, text);
	}

	std::vector<std::string> Recent()
	{
		std::lock_guard l(g_lock);
		return { g_recent.begin(), g_recent.end() };
	}

	std::string Status()
	{
		std::lock_guard l(g_lock);
		if (!g_cfg.enabled) {
			return "Notifications: off";
		}
		int on = 0;
		for (auto b : g_cfg.types) {
			on += b ? 1 : 0;
		}
		return std::format("Notifications: on ({} of {} types, {}{})", on, kTypes, g_cfg.audience == kPlayer ? "player" : g_cfg.audience == kEveryone ? "everyone" : "player + followers",
			g_cfg.logOnly ? ", log only" : "");
	}
}
