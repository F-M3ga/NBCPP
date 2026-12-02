#pragma once

// Console command "nbcpp ..." and the (unbound by default) on/off hotkey.

namespace NBCPP::Commands
{
	void Install();        // after kDataLoaded
	void InstallHotkey();  // after kDataLoaded

	// Runs one command line ("set Breasts Big") and returns the text to show. Main thread.
	std::string Run(const std::string& a_line);
}
