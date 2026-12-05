#pragma once

// Self-test: checks every optional part of NBCPP on THIS mod list and shows PASS / FAIL / NOT USED, plus live tests
// that switch something on or off on a character for a few seconds and then undo it themselves.
// Nothing here changes files of other mods; the report goes to NBCPP/SelfTest.txt (MO2: Overwrite).

namespace NBCPP::SelfTest
{
	enum class State : std::uint8_t { Waiting, Pass, Warn, Fail, Skip };
	struct Result
	{
		std::string group;   // "CBPC", "SMP", "Shape", ...
		std::string name;    // what was tested
		State state{ State::Waiting };
		std::string detail;  // what was found / what to do
	};

	void RunAll();                 // main thread; a few results arrive a moment later (Papyrus answers)
	std::vector<Result> Results();
	bool Ran();
	std::string WriteReport();     // NBCPP/SelfTest.txt
	const char* StateText(State a_state);

	// Live tests on a character (each one undoes itself). Returns a status line.
	struct Live
	{
		const char* id;
		const char* label;
		const char* help;
	};
	const std::vector<Live>& LiveTests();
	std::string RunLive(const std::string& a_id, RE::Actor* a_actor);  // main thread
	std::string LastLive();
}
