#include "Log.h"

namespace NBCPP::Log
{
	namespace
	{
		std::mutex g_lock;
		std::deque<Entry> g_recent;
		std::atomic<bool> g_debug{ false };
		std::atomic<int> g_errors{ 0 };

		std::string Now()
		{
			auto t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
			std::tm tm{};
			localtime_s(&tm, &t);
			char buf[16]{};
			std::strftime(buf, sizeof(buf), "%H:%M:%S", &tm);
			return buf;
		}

		const char* Hint(Code c)
		{
			switch (c) {
			case Code::E001_CBPCNotFound:
				return "CBPC 1.8.0+ not found or its API did not answer. Type 'cbpc reload' in the console.";
			case Code::E002_FileNotOwned:
				return "File exists but was not created by NBCPP - left untouched.";
			case Code::E003_WriteFailed:
				return "Could not write a file. Check that the game folder is not read-only.";
			case Code::E004_PresetParse:
				return "A preset file has an invalid line - the line was skipped.";
			case Code::E005_ActorNotFound:
				return "NPC not found or not loaded - will be applied when it loads.";
			case Code::E006_FSMPNotFound:
				return "Faster HDT-SMP (DynamicHDT) not found - SMP part skipped.";
			case Code::E007_SMPQueryFailed:
				return "FSMP did not answer a physics file query.";
			case Code::E008_SMPFileMissing:
				return "SMP xml not found as a loose file (maybe inside a BSA) - cannot be adjusted.";
			case Code::E009_SMPReloadFailed:
				return "FSMP refused to load the adjusted physics file.";
			case Code::E010_VMUnavailable:
				return "Papyrus VM not available yet.";
			case Code::E011_Exception:
				return "Unexpected internal error - please report this line.";
			case Code::E012_SMPXmlInvalid:
				return "SMP xml could not be understood - left unchanged.";
			case Code::E013_PresetSaveFailed:
				return "Preset could not be saved.";
			case Code::E014_ManagedListParse:
				return "ManagedNPCs.json has an invalid entry - skipped.";
			case Code::E015_DirectoryError:
				return "Could not read or create a folder.";
			case Code::E016_JsonInvalid:
				return "A json file could not be read - it was ignored (your file was NOT changed).";
			case Code::E017_CollisionConfig:
				return "A CBPC collision config could not be used as a base.";
			case Code::E018_ConditionUnknown:
				return "A CBPC condition could not be evaluated by NBCPP (Inspect may be incomplete).";
			case Code::W123_CollisionNumbers:
				return "A collision config from another mod or tool has lines CBPC cannot read (often a decimal comma like 1,25 instead of 1.25). NBCPP leaves those lines out of its own copies. Fix or regenerate that file; NBCPP never edits it.";
			case Code::E023_ShapeFiles:
				return "NBCPP could not write one of its own CBPC profile files (shape / scene) - check the Data\\SKSE\\Plugins folder rights.";
			case Code::E021_OutputFolder:
				return "SMP Editor output folder not set or not usable - set [Output] Folder to an EMPTY mod folder (e.g. MO2 mods\\NBCPP Output).";
			case Code::E022_LabBuild:
				return "SMP Editor could not build the physics file - your base file was not changed.";
			case Code::E019_MigrationFailed:
				return "Importing NBPP data failed - NBPP files were not changed.";
			case Code::E020_ConsoleCommand:
				return "Console command could not be registered or used.";
			default:
				return "";
			}
		}
	}

	void Init(bool a_debug)
	{
		g_debug = a_debug;
		if (auto l = spdlog::default_logger()) {
			l->set_level(a_debug ? spdlog::level::debug : spdlog::level::info);
		}
	}

	bool DebugEnabled() { return g_debug; }

	std::string CodeString(Code a_code)
	{
		const int v = static_cast<int>(a_code);
		return std::format("NBCPP-{}{:03}", v >= 100 ? 'W' : 'E', v);
	}

	namespace
	{
		std::mutex g_hookLock;
		std::function<void(const std::string&, const std::string&, bool)> g_hook;
		thread_local bool g_inHook{ false };
	}

	void SetIssueHook(std::function<void(const std::string&, const std::string&, bool)> a_hook)
	{
		std::lock_guard l(g_hookLock);
		g_hook = std::move(a_hook);
	}

	void Issue(Code a_code, const std::string& a_message)
	{
		const bool isError = static_cast<int>(a_code) < 100;
		const auto code = CodeString(a_code);
		const auto hint = Hint(a_code);
		if (isError) {
			logger::error("[{}] {}{}{}", code, a_message, *hint ? " | " : "", hint);
			++g_errors;
		} else {
			logger::warn("[{}] {}", code, a_message);
		}
		{
			std::lock_guard lock(g_lock);
			g_recent.push_back({ Now(), code, a_message, isError });
			while (g_recent.size() > 50) {
				g_recent.pop_front();
			}
		}
		std::function<void(const std::string&, const std::string&, bool)> hook;
		{
			std::lock_guard l(g_hookLock);
			hook = g_hook;
		}
		if (hook && !g_inHook) {
			g_inHook = true;
			try {
				hook(code, a_message, isError);
			} catch (...) {
			}
			g_inHook = false;
		}
	}

	void Info(const std::string& a_message) { logger::info("{}", a_message); }

	void Debug(const std::string& a_message)
	{
		if (g_debug) {
			logger::debug("{}", a_message);
		}
	}

	std::vector<Entry> Recent()
	{
		std::lock_guard lock(g_lock);
		return { g_recent.begin(), g_recent.end() };
	}

	void ClearRecent()
	{
		std::lock_guard lock(g_lock);
		g_recent.clear();
		g_errors = 0;
	}

	int ErrorCount() { return g_errors; }
}
