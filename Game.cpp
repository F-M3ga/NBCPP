#include "Game.h"
#include "Log.h"
#include "Util.h"

namespace NBCPP::Game
{
	namespace
	{
		std::mutex g_lock;
		Snapshot g_snapshot;
		std::uint64_t g_generation{ 0 };

		bool HasBadChars(std::string_view s)
		{
			// characters that would break CBPC's condition parser or our files
			return s.find_first_of("()[]{}#=;|") != std::string_view::npos;
		}

		ActorInfo InfoFor(RE::Actor* a_actor, RE::Actor* a_player)
		{
			ActorInfo info;
			info.key = KeyFor(a_actor);
			info.name = NameFor(a_actor);
			if (a_player && a_player != a_actor) {
				info.distance = a_player->GetPosition().GetDistance(a_actor->GetPosition());
			}
			if (auto base = a_actor->GetActorBase()) {
				info.female = base->IsFemale();
			}
			return info;
		}

		void DoRefresh()
		{
			Snapshot snap;
			NBCPP_TRY_BEGIN
			auto player = RE::PlayerCharacter::GetSingleton();
			if (player) {
				snap.player = InfoFor(player, player);
			}
			if (auto ref = RE::Console::GetSelectedRef(); ref) {
				if (auto actor = ref->As<RE::Actor>(); actor) {
					snap.console = InfoFor(actor, player);
				}
			}
			if (auto lists = RE::ProcessLists::GetSingleton(); lists) {
				for (auto& handle : lists->highActorHandles) {
					auto ptr = handle.get();
					auto actor = ptr.get();
					if (!actor || actor == player || actor->IsDead()) {
						continue;
					}
					snap.nearby.push_back(InfoFor(actor, player));
				}
			}
			std::sort(snap.nearby.begin(), snap.nearby.end(), [](const ActorInfo& a, const ActorInfo& b) { return a.distance < b.distance; });
			NBCPP_TRY_END("Game::Refresh")

			std::lock_guard lock(g_lock);
			snap.generation = ++g_generation;
			g_snapshot = std::move(snap);
		}
	}

	std::string NameFor(RE::Actor* a_actor)
	{
		if (!a_actor) {
			return {};
		}
		const char* n = a_actor->GetName();
		std::string name = (n && *n) ? n : "";
		for (auto& c : name) {
			if (c == '\r' || c == '\n') {
				c = ' ';
			}
		}
		return name.empty() ? KeyFor(a_actor) : name;
	}

	std::string KeyFor(RE::Actor* a_actor)
	{
		if (!a_actor) {
			return {};
		}
		if (a_actor == RE::PlayerCharacter::GetSingleton()) {
			return "Player";
		}
		const auto id = a_actor->GetFormID();
		if ((id >> 24) == 0xFF) {
			return std::format("{:08X}", id);  // spawned in game: only valid in this save
		}
		auto file = a_actor->GetFile(0);
		if (!file) {
			return std::format("{:08X}", id);
		}
		std::string fileName{ file->GetFilename() };
		if (fileName.empty() || HasBadChars(fileName)) {
			return std::format("{:08X}", id);  // load order dependent fallback
		}
		const std::uint32_t local = (id >> 24) == 0xFE ? (id & 0xFFF) : (id & 0xFFFFFF);
		return std::format("{}|{:06X}", fileName, local);
	}

	RE::Actor* FindActor(const std::string& a_key)
	{
		if (a_key.empty()) {
			return nullptr;
		}
		if (a_key == "Player") {
			return RE::PlayerCharacter::GetSingleton();
		}
		RE::TESForm* form = nullptr;
		auto bar = a_key.find('|');
		if (bar == std::string::npos) {
			std::uint32_t id = 0;
			auto [p, ec] = std::from_chars(a_key.data(), a_key.data() + a_key.size(), id, 16);
			if (ec == std::errc{}) {
				form = RE::TESForm::LookupByID(id);
			}
		} else {
			std::uint32_t local = 0;
			auto idStr = a_key.substr(bar + 1);
			auto [p, ec] = std::from_chars(idStr.data(), idStr.data() + idStr.size(), local, 16);
			if (ec == std::errc{}) {
				if (auto dh = RE::TESDataHandler::GetSingleton()) {
					form = dh->LookupForm(local, a_key.substr(0, bar));
				}
			}
		}
		return form ? form->As<RE::Actor>() : nullptr;
	}

	void RequestRefresh()
	{
		if (auto task = SKSE::GetTaskInterface(); task) {
			task->AddTask([]() { DoRefresh(); });
		}
	}

	Snapshot GetSnapshot()
	{
		std::lock_guard lock(g_lock);
		return g_snapshot;
	}
}
