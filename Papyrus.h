#pragma once

// Calling Papyrus native functions of other mods (FSMP DynamicHDT, NiOverride) from C++.

namespace NBCPP::Papyrus
{
	using Fn = std::function<void(const RE::BSScript::Variable&)>;

	// Asynchronous: a_cb runs later on the Papyrus thread. Returns false when the call could not be queued.
	bool Call(const char* a_class, const char* a_function, RE::BSScript::IFunctionArguments* a_args, Fn a_cb);
	// Calls a member function of the script a_script attached to a_form (e.g. a quest script). False = not bound / not queued.
	bool CallMethod(RE::TESForm* a_form, const char* a_script, const char* a_function, RE::BSScript::IFunctionArguments* a_args, Fn a_cb);
}

namespace NBCPP::Scheduler
{
	// Runs a_fn on the game's main thread after a_delaySeconds. Jobs with the same id are merged (debounced).
	void Schedule(const std::string& a_id, float a_delaySeconds, std::function<void()> a_fn);
	void Start();
}
