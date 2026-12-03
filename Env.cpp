// Separate file because it needs <Windows.h>.
#include "Game.h"

#include <Windows.h>

namespace NBCPP::Env
{
	bool FSMPLoaded()
	{
		return GetModuleHandleW(L"hdtSMP64.dll") != nullptr;
	}

	bool SPSLoaded()
	{
		return GetModuleHandleW(L"SchlongPhysicsSwapper.dll") != nullptr;
	}

	bool PPALoaded()
	{
		return GetModuleHandleW(L"AccuratePenetration.dll") != nullptr;
	}

	bool MenuFrameworkLoaded()
	{
		return GetModuleHandleW(L"SKSEMenuFramework.dll") != nullptr;
	}

	bool OldNbppLoaded()
	{
		return GetModuleHandleW(L"NBPP.dll") != nullptr;
	}

	bool ModuleLoaded(const char* a_dll)
	{
		return GetModuleHandleA(a_dll) != nullptr;
	}

	bool ScriptExists(const char* a_pexName)
	{
		std::error_code ec;
		return std::filesystem::exists(std::filesystem::path("Data/Scripts") / (std::string(a_pexName) + ".pex"), ec);
	}

	std::string Describe()
	{
		return std::format("FSMP {}, SPS {}, PPA {}, SKSE Menu Framework {}",
			FSMPLoaded() ? "loaded" : "not found",
			SPSLoaded() ? "loaded" : "not found",
			PPALoaded() ? "loaded" : "not found",
			MenuFrameworkLoaded() ? "loaded" : "not found");
	}
}
