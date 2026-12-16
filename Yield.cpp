#include "Yield.h"
#include "Apply.h"
#include "Config.h"
#include "Game.h"
#include "Log.h"
#include "Util.h"

#include <cstring>

namespace NBCPP::Yield
{
	namespace
	{
		const std::filesystem::path kYieldDir{ "Data/SKSE/Plugins/NBCPP/Yield" };

		std::mutex g_lock;
		std::vector<Claim> g_fileClaims;
		std::map<std::string, Claim> g_msgClaims;  // sender -> claim
		std::set<std::string> g_yielded;           // lower case region names (active claims, StepAside on)

		bool PluginLoaded(const std::string& a_name)
		{
			auto dh = RE::TESDataHandler::GetSingleton();
			return dh && dh->LookupModByName(a_name) != nullptr;
		}

		// lock held
		void Rebuild()
		{
			g_yielded.clear();
			if (!Config().yieldOn) {
				return;
			}
			auto add = [](const Claim& c) {
				if (!c.active) {
					return;
				}
				for (auto& r : c.regions) {
					if (Util::IEquals(r, "all")) {
						for (auto& reg : Config().regions) {
							g_yielded.insert(Util::Lower(reg.name));
						}
					} else {
						g_yielded.insert(Util::Lower(r));
					}
				}
			};
			for (auto& c : g_fileClaims) {
				add(c);
			}
			for (auto& [_, c] : g_msgClaims) {
				add(c);
			}
		}

		std::vector<std::string> CleanRegions(const std::string& a_list)
		{
			std::vector<std::string> out;
			for (auto& x : Util::SplitList(a_list)) {
				auto t = Util::Trim(x);
				if (t.empty()) {
					continue;
				}
				if (Util::IEquals(t, "all")) {
					out.push_back("all");
					continue;
				}
				if (auto r = Config().FindRegion(t)) {
					out.push_back(r->name);
				} else if (Util::IEquals(t, "Thighs")) {
					out.push_back("Legs");  // common name in other mods
				} else {
					Log::Info("Other physics mods: unknown body part '" + t + "' ignored");
				}
			}
			return out;
		}

		std::vector<Claim> ReadFiles()
		{
			std::vector<Claim> out;
			std::error_code ec;
			if (!std::filesystem::exists(kYieldDir, ec)) {
				return out;
			}
			for (std::filesystem::directory_iterator it(kYieldDir, ec), end; !ec && it != end; it.increment(ec)) {
				if (!it->is_regular_file(ec) || !Util::IEquals(it->path().extension().string(), ".ini")) {
					continue;
				}
				Claim c;
				c.source = "Yield\\" + it->path().filename().string();
				c.mod = it->path().stem().string();
				bool enabled = true;
				std::string whenDll, whenPlugin;
				for (auto& e : Util::ParseIni(it->path())) {
					if (!Util::IEquals(e.section, "Yield")) {
						continue;
					}
					if (Util::IEquals(e.key, "Mod")) c.mod = Util::Trim(e.value);
					else if (Util::IEquals(e.key, "Regions")) c.regions = CleanRegions(e.value);
					else if (Util::IEquals(e.key, "Enabled")) enabled = Util::ParseBool(e.value, true);
					else if (Util::IEquals(e.key, "WhenDll")) whenDll = Util::Trim(e.value);
					else if (Util::IEquals(e.key, "WhenPlugin")) whenPlugin = Util::Trim(e.value);
				}
				c.active = enabled && !c.regions.empty();
				if (!enabled) {
					c.note = "Enabled = false";
				} else if (c.regions.empty()) {
					c.note = "no body parts (Regions =)";
				}
				if (c.active && !whenDll.empty() && !Env::ModuleLoaded(whenDll.c_str())) {
					c.active = false;
					c.note = whenDll + " is not loaded";
				}
				if (c.active && !whenPlugin.empty() && !PluginLoaded(whenPlugin)) {
					c.active = false;
					c.note = whenPlugin + " is not active";
				}
				out.push_back(std::move(c));
			}
			return out;
		}
	}

	void Init()
	{
		auto files = ReadFiles();
		{
			std::lock_guard l(g_lock);
			g_fileClaims = std::move(files);
			Rebuild();
		}
		// Status() takes the lock itself: log only after it is released (1.8.0 bug: deadlock exception at data loaded)
		Log::Info("Other physics mods: " + Status());
	}

	void Reload()
	{
		auto files = ReadFiles();
		bool changed = false;
		{
			std::lock_guard l(g_lock);
			auto before = g_yielded;
			g_fileClaims = std::move(files);
			Rebuild();
			changed = before != g_yielded;
		}
		if (changed) {
			Apply::Request(0.2f);
		}
	}

	void OnMessage(SKSE::MessagingInterface::Message* a_msg)
	{
		if (!a_msg || (a_msg->type != kMsgYield && a_msg->type != kMsgRelease)) {
			return;
		}
		NBCPP_TRY_BEGIN
		const std::string sender = a_msg->sender ? a_msg->sender : "unknown mod";
		std::string data;
		if (a_msg->data && a_msg->dataLen > 0) {
			const auto* p = static_cast<const char*>(a_msg->data);
			data.assign(p, strnlen(p, a_msg->dataLen));
		}
		bool changed = false;
		{
			std::lock_guard l(g_lock);
			auto before = g_yielded;
			if (a_msg->type == kMsgYield) {
				Claim c;
				c.mod = sender;
				c.source = "SKSE message";
				c.regions = CleanRegions(data.empty() ? std::string("all") : data);
				c.active = !c.regions.empty();
				g_msgClaims[sender] = std::move(c);
			} else {
				g_msgClaims.erase(sender);
			}
			Rebuild();
			changed = before != g_yielded;
		}
		Log::Info(std::format("Other physics mods: {} {} '{}'", sender, a_msg->type == kMsgYield ? "takes over" : "releases", data));
		if (changed && RE::TESDataHandler::GetSingleton()) {
			Apply::Request(0.5f);
		}
		NBCPP_TRY_END("Yield::OnMessage")
	}

	bool RegionYielded(const std::string& a_region)
	{
		std::lock_guard l(g_lock);
		return !g_yielded.empty() && g_yielded.count(Util::Lower(a_region)) > 0;
	}

	std::vector<std::string> YieldedRegions()
	{
		std::lock_guard l(g_lock);
		std::vector<std::string> out;
		for (auto& r : Config().regions) {
			if (g_yielded.count(Util::Lower(r.name))) {
				out.push_back(r.name);
			}
		}
		return out;
	}

	std::vector<Claim> Claims()
	{
		std::lock_guard l(g_lock);
		auto out = g_fileClaims;
		for (auto& [_, c] : g_msgClaims) {
			out.push_back(c);
		}
		return out;
	}

	std::string Status()
	{
		std::vector<std::string> regs;
		std::size_t claims = 0;
		{
			std::lock_guard l(g_lock);
			claims = g_fileClaims.size() + g_msgClaims.size();
		}
		regs = YieldedRegions();
		if (!Config().yieldOn) {
			return "step aside is OFF (Settings.ini [OtherPhysicsMods])";
		}
		if (regs.empty()) {
			return claims ? std::format("{} claim(s), none active - NBCPP handles every body part", claims) : "no other physics mod registered - NBCPP handles every body part";
		}
		std::string s;
		for (auto& r : regs) {
			s += (s.empty() ? "" : ", ") + r;
		}
		return "NBCPP steps aside for: " + s;
	}
}
