#pragma once

// On-screen notifications (top left, like Skyrim's own messages): what NBCPP does to whom.
// Off by default. Every type has its own switch, messages are rate limited and bundled ("+6 more").

namespace NBCPP::Notify
{
	enum class Type : int
	{
		Preset = 0,   // preset given to a character (+ where it comes from: NPC assignment, rule, Quick distribute, Shape)
		Shape,        // shape mode step changed
		Collision,    // adaptive collision updated
		Culling,      // physics culled / restored by distance
		Scene,        // OStim scene action
		GT,           // GT Softbody Ultra / GT preset
		Reload,       // CBPC reload / SMP file swap
		Distribute,   // Quick distribute run
		Backup,       // backup / restore
		Error,        // NBCPP errors
		kCount
	};
	const char* TypeName(Type a_type);
	const char* TypeHelp(Type a_type);

	enum Audience : int { kPlayer = 0, kPlayerFollowers = 1, kEveryone = 2 };

	struct Settings
	{
		bool enabled{ false };
		std::array<bool, static_cast<std::size_t>(Type::kCount)> types{ true, false, false, false, true, true, false, true, true, true };
		int audience{ kPlayerFollowers };
		int maxPerWindow{ 3 };       // messages shown per window, the rest is bundled
		float windowSeconds{ 6.0f };
		bool logOnly{ false };       // write to NBCPP.log only, nothing on screen
		bool showSource{ true };     // "(rule X)" behind a preset
		float presetDelay{ 3.0f };   // seconds after a character loads before its presets are reported
	};

	Settings Get();
	void Set(const Settings& a_settings);  // saves NBCPP/Notify.ini
	void Init();                           // data loaded: settings + load event + error hook

	// Thread safe. a_actor = who it is about (nullptr = general message, only the type switch counts).
	void Send(Type a_type, RE::Actor* a_actor, const std::string& a_text);
	void SendGlobal(Type a_type, const std::string& a_text);
	bool Wants(Type a_type, RE::Actor* a_actor);  // main thread: would Send show / log it?

	// Main thread: "Aela - Breasts: Firm_Big (rule X), Butt: ..." as a Preset notification
	void ReportPresets(RE::Actor* a_actor, const std::string& a_reason = {});

	std::vector<std::string> Recent();  // last messages (also the log-only ones), newest last
	std::string Status();
}
