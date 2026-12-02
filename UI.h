#pragma once

namespace NBCPP::UI
{
	// Registers the "NBCPP" section in SKSE Menu Framework (if installed).
	void Register();

	// Writes NBCPP/Report.txt with everything useful for bug reports.
	std::string WriteReport();
}
