#pragma once

namespace NBCPP::UI
{
	// Registers the "NBCPP" section in SKSE Menu Framework (if installed).
	void Register();
	void RegisterLab();  // "SMP Lab" + "Troubleshoot" pages (UILab.cpp)
	void RegisterExtras();   // "Dashboard" (UIShape.cpp)
	void RegisterExtras2();  // "Shape" + "GT & Scenes" + "Self-test" (UIShape.cpp)
	void RegisterQuickDistribute();    // "Quick distribute" (UI14.cpp)
	void RegisterPerformanceBackups(); // "Performance" + "Backups" (UI14.cpp)
	void RegisterReset();              // "(Auto) Reset Physics" (UIReset.cpp)
	// The Register* functions only collect the pages; Register() adds them to the menu in one fixed order.
	using PageFn = void (*)();  // = SKSE Menu Framework RenderFunction (__stdcall is ignored on x64)
	void AddPage(const char* a_id, PageFn a_fn);

	// Writes NBCPP/Report.txt with everything useful for bug reports.
	std::string WriteReport();

	// ---- shared widgets ----
	std::string KeyNameOf(std::uint32_t a_scanCode);  // "F5", "Num 7", "(off)"
	enum PickKind : int { kPickRaces = 0, kPickFactions, kPickKeywords, kPickNpcs, kPickBases, kPickCount };
	// "+" dropdown next to a comma separated list field: pick from what is in the game; free typing keeps working.
	bool ListPicker(const char* a_id, int a_kind, char* a_buf, std::size_t a_size, std::vector<std::string>& a_list);
	// ---- Simple / advanced view (Settings.ini [UI] ShowAdvanced; no restart, the tabs stay) ----
	bool AdvancedOn();
	// The "Show advanced settings" checkbox (saved at once).
	void AdvancedToggle();
	// Top of an (Advanced) page: when advanced is off it draws a short intro + the checkbox and returns false.
	bool AdvancedPage(const char* a_intro);
	// Inside a simple page: a one-line hint that more settings exist.
	void AdvancedHint(const char* a_what);
	// Notifications block of the Troubleshoot page (UI14.cpp)
	void RenderNotificationsSection();
}
