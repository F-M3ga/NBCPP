#pragma once

// 1.8 "Other physics mods": NBCPP steps aside for body parts another physics mod takes over.
// A mod (or the player) claims body parts in one of two ways:
//   1. a file NBCPP/Yield/<anything>.ini   ([Yield] Mod = ..., Regions = Breasts, Butt, WhenDll = x.dll, WhenPlugin = y.esp)
//   2. an SKSE message to "NBCPP": type kMsgYield / kMsgRelease, data = "Breasts,Butt" (zero terminated, "all" = every part)
// While a claim is active NBCPP writes no CBPC, collision or SMP values for those body parts and shape mode leaves them
// alone. Nothing of the other mod is changed. Settings.ini [OtherPhysicsMods] StepAside = false turns all of this off.

namespace NBCPP::Yield
{
	inline constexpr std::uint32_t kMsgYield = 0x4E424359;    // 'NBCY'
	inline constexpr std::uint32_t kMsgRelease = 0x4E424352;  // 'NBCR'

	struct Claim
	{
		std::string mod;                   // "Soft Body Physics" / the SKSE plugin name that sent the message
		std::vector<std::string> regions;  // "Breasts", ... ("all" = every region)
		std::string source;                // "Yield\\SBP.ini" or "SKSE message"
		bool active{ false };              // condition met (dll / plugin loaded) and enabled
		std::string note;                  // why not active
	};

	void Init();     // data loaded: reads NBCPP/Yield/*.ini
	void Reload();   // reads the files again and re-applies when something changed
	void OnMessage(SKSE::MessagingInterface::Message* a_msg);  // any sender

	bool RegionYielded(const std::string& a_region);  // thread safe, cheap
	std::vector<std::string> YieldedRegions();
	std::vector<Claim> Claims();
	std::string Status();  // one line
}
