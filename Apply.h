#pragma once

// Turns NPC assignments + rules into CBPC files (CBPConfig_NBCPP_*.txt, CBPCollisionConfig_NBCPP_*.txt),
// asks CBPC to reload and updates SMP. Only files that start with the NBCPP marker are ever changed or removed.

namespace NBCPP::Apply
{
	// Main thread. Writes / removes files, reloads CBPC only when a file changed (or a_forceReload), updates SMP.
	std::string ApplyAll(bool a_forceReload = false);

	// Thread safe: runs ApplyAll on the main thread after a_delaySeconds (merged when called again).
	void Request(float a_delaySeconds = 0.0f);

	// Called after every edit in the menu: applies automatically when [Live] AutoApply is on.
	void NotifyEdited();

	// Global on/off ("Disable NBCPP" puts every NPC back to your normal CBPC/SMP setup).
	std::string SetEnabled(bool a_enabled);
	void ToggleEnabled();

	// Removes CBPConfig_NBPP_*.txt files that the old NBPP mod generated (only files with its marker).
	std::string RemoveOldNbppFiles();

	// Files NBCPP currently has in Data/SKSE/Plugins (for the Status tab).
	std::vector<std::string> GeneratedFiles();

	// Runtime rules (weight / body morph): event sink + evaluation of loaded NPCs.
	void Init();
	void OnGameLoaded();
	void EvaluateRuntime(RE::Actor* a_actor);

	std::string LastStatus();

	// Main thread. OStim scene with "pre-NBCPP physics" started / ended: rewrite the files (the scene characters left
	// out or back in) and reload CBPC even while CBPC reloads are held for the scene.
	void ApplySceneSwitch();
	// A CBPC reload was held back during a scene ("complete ignore"): do it now (thread safe, no-op otherwise).
	void ReleaseHeldReload();
}
