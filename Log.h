#pragma once

// Error codes are stable so a user can report "NBCPP-E012" and we know what happened.
// Every issue is written to NBCPP.log and kept in a small list shown in the Status tab.

namespace NBCPP::Log
{
	enum class Code : int
	{
		// errors
		E001_CBPCNotFound = 1,
		E002_FileNotOwned = 2,
		E003_WriteFailed = 3,
		E004_PresetParse = 4,
		E005_ActorNotFound = 5,
		E006_FSMPNotFound = 6,
		E007_SMPQueryFailed = 7,
		E008_SMPFileMissing = 8,
		E009_SMPReloadFailed = 9,
		E010_VMUnavailable = 10,
		E011_Exception = 11,
		E012_SMPXmlInvalid = 12,
		E013_PresetSaveFailed = 13,
		E014_ManagedListParse = 14,
		E015_DirectoryError = 15,
		E016_JsonInvalid = 16,
		E017_CollisionConfig = 17,
		E018_ConditionUnknown = 18,
		E019_MigrationFailed = 19,
		E020_ConsoleCommand = 20,
		// warnings
		W101_UnknownAlias = 101,
		W102_SPSGenitalsSkipped = 102,
		W103_PresetMissing = 103,
		W104_RegionMissing = 104,
		W105_MenuFrameworkMissing = 105,
		W106_SMPConstraintTypeSkipped = 106,
		W107_ValueClamped = 107,
		W108_NoBaseValue = 108,
		W109_VersionOld = 109,
		W110_OldNbppActive = 110,
		W111_MorphUnavailable = 111,
		W112_RuleSkipped = 112,
		W113_SmpPingPong = 113,
		W114_AliasWithSpace = 114,
		W115_LabPingPong = 115,
		W116_LabCheck = 116,
		W117_ShapeMeasure = 117,
		W118_CbpcInterpolation = 118,
		W119_Skee = 119,
		W120_Scenes = 120,
		W121_GT = 121,
		W122_Ultra = 122,
		W123_CollisionNumbers = 123,
		E023_ShapeFiles = 23,
		E021_OutputFolder = 21,
		E022_LabBuild = 22,
	};

	struct Entry
	{
		std::string time;
		std::string code;  // "NBCPP-E012"
		std::string message;
		bool error{ false };
	};

	void Init(bool a_debug);
	bool DebugEnabled();

	void Issue(Code a_code, const std::string& a_message);
	// Called after every Issue (code, message, error). Used by on-screen notifications. Must not call Issue.
	void SetIssueHook(std::function<void(const std::string&, const std::string&, bool)> a_hook);
	void Info(const std::string& a_message);
	void Debug(const std::string& a_message);

	std::string CodeString(Code a_code);
	std::vector<Entry> Recent();  // newest last, max 50
	void ClearRecent();
	int ErrorCount();
}

#define NBCPP_TRY_BEGIN try {
#define NBCPP_TRY_END(where)                                                                                           \
	}                                                                                                                 \
	catch (const std::exception& e)                                                                                   \
	{                                                                                                                 \
		NBCPP::Log::Issue(NBCPP::Log::Code::E011_Exception, std::string(where) + ": " + e.what());                       \
	}                                                                                                                 \
	catch (...)                                                                                                       \
	{                                                                                                                 \
		NBCPP::Log::Issue(NBCPP::Log::Code::E011_Exception, std::string(where) + ": unknown exception");                \
	}
