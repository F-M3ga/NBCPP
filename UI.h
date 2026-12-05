#pragma once

namespace NBCPP::UI
{
	// Registers the "NBCPP" section in SKSE Menu Framework (if installed).
	void Register();
	void RegisterLab();  // "SMP Lab" + "Troubleshoot" pages (UILab.cpp)
	void RegisterExtras();   // "Dashboard" (UIShape.cpp)
	void RegisterExtras2();  // "Shape" + "GT & Scenes" (UIShape.cpp)

	// Writes NBCPP/Report.txt with everything useful for bug reports.
	std::string WriteReport();
}
