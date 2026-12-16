#include "Apply.h"
#include "Backup.h"
#include "Distribute.h"
#include "Engines.h"
#include "Notify.h"
#include "Perf.h"
#include "CBPCApi.h"
#include "Commands.h"
#include "Config.h"
#include "Data.h"
#include "Lab.h"
#include "Integrations.h"
#include "Shape.h"
#include "Game.h"
#include "Log.h"
#include "Papyrus.h"
#include "Reset.h"
#include "SMP.h"
#include "UI.h"
#include "Yield.h"

namespace
{
	void SetupLog()
	{
		auto dir = logger::log_directory();
		if (!dir) {
			return;
		}
		auto path = *dir / "NBCPP.log";
		auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path.string(), true);
		auto log = std::make_shared<spdlog::logger>("NBCPP", std::move(sink));
		log->set_level(spdlog::level::info);
		log->flush_on(spdlog::level::debug);
		log->set_pattern("[%H:%M:%S.%e] [%l] %v");
		spdlog::set_default_logger(std::move(log));
	}

	// 1.8: messages from other SKSE plugins (any sender): "NBCPP, step aside for these body parts"
	void OnAnyMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		NBCPP::Yield::OnMessage(a_msg);
	}

	void OnMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		NBCPP_TRY_BEGIN
		switch (a_msg->type) {
		case SKSE::MessagingInterface::kPostPostLoad:
			// CBPC registers its API listener at kPostLoad, so it can answer now.
			if (!CBPC::GetInterface()) {
				NBCPP::Log::Issue(NBCPP::Log::Code::E001_CBPCNotFound, "at startup");
			}
			NBCPP::Shape::OnPostLoad();  // RaceMenu body morph interface (optional)
			break;
		case SKSE::MessagingInterface::kDataLoaded:
			NBCPP::Log::Info("Environment: " + NBCPP::Env::Describe());
			if (NBCPP::Env::OldNbppLoaded()) {
				NBCPP::Log::Issue(NBCPP::Log::Code::W110_OldNbppActive, "NBPP.dll (the old mod) is also loaded - disable it in your mod manager");
			}
			NBCPP::Scheduler::Start();
			NBCPP::Store::Get().LoadAll();
			try {
				NBCPP::Yield::Init();   // 1.8: body parts other physics mods take over (before the first apply)
			} catch (const std::exception& e) {
				NBCPP::Log::Info(std::string("Other physics mods could not start (NBCPP keeps going): ") + e.what());
			}
			NBCPP::Backup::Init();
			NBCPP::Notify::Init();
			NBCPP::Perf::Init();        // frame budget + pauses before the first jobs run
			NBCPP::Futa::Init();        // known futa characters: part of rule / group conditions
			NBCPP::Distribute::Init();  // the active Quick distribute set is part of the first apply
			NBCPP::Engine::Init();
			NBCPP::SMP::Init();
			NBCPP::Apply::Init();
			NBCPP::Lab::Init();
			NBCPP::Shape::Init();
			NBCPP::GT::Init();
			NBCPP::Scenes::Init();
			NBCPP::Reset::Init();
			NBCPP::Commands::Install();
			NBCPP::Commands::InstallHotkey();
			NBCPP::UI::Register();
			break;
		case SKSE::MessagingInterface::kPostLoadGame:
		case SKSE::MessagingInterface::kNewGame:
			NBCPP::SMP::ClearBlocked();
			NBCPP::Perf::OnGameLoaded();
			NBCPP::Distribute::OnGameLoaded();
			NBCPP::Futa::OnGameLoaded();
			NBCPP::Engine::OnGameLoaded();
			NBCPP::Apply::OnGameLoaded();
			NBCPP::Lab::OnGameLoaded();
			NBCPP::GT::OnGameLoaded();
			NBCPP::Shape::OnGameLoaded();
			NBCPP::Scenes::OnGameLoaded();
			NBCPP::Reset::OnGameLoaded();
			if (NBCPP::Config().smpEnabled && NBCPP::Config().smpAutoApply) {
				NBCPP::SMP::ScheduleAll(NBCPP::Config().smpApplyDelaySeconds);
			}
			break;
		default:
			break;
		}
		NBCPP_TRY_END("OnMessage")
	}
}

SKSE_PLUGIN_LOAD(const SKSE::LoadInterface* a_skse)
{
	SKSE::Init(a_skse);
	SetupLog();
	logger::info("NBCPP - NPC Body and Collision Physics Presets {} loaded", SKSE::PluginDeclaration::GetSingleton()->GetVersion().string());

	auto messaging = SKSE::GetMessagingInterface();
	if (!messaging || !messaging->RegisterListener(OnMessage)) {
		logger::error("Could not register the SKSE messaging listener");
		return false;
	}
	if (!messaging->RegisterListener(nullptr, OnAnyMessage)) {
		logger::warn("Could not register the listener for other plugins (other physics mods cannot ask NBCPP to step aside by message)");
	}
	return true;
}
