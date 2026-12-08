#include "Backup.h"
#include "Lab.h"
#include "Config.h"
#include "Diag.h"
#include "Integrations.h"
#include "Game.h"
#include "Log.h"
#include "Papyrus.h"
#include "Resolve.h"
#include "SMP.h"
#include "Util.h"

namespace NBCPP::Lab
{
	bool Group::Neutral() const
	{
		auto one = [](float v) { return std::fabs(v - 1.0f) < 1e-4f; };
		return one(mass) && one(inertia) && one(stiffness) && one(follow) && one(damping) && !gravity && !bodyDamping && !up && !down && !side && !rest && !lagRange;
	}

	namespace
	{
		using Clock = std::chrono::steady_clock;

		const std::string kLivePrefix = "SKSE\\Plugins\\NBCPP\\Live\\";
		const std::string kHdtPrefix = "SKSE\\Plugins\\hdtSkinnedMeshConfigs\\";
		const auto g_sessionStart = std::filesystem::file_time_type::clock::now();

		std::mutex g_lock;
		State g_state;
		bool g_wantLive{ false };  // live tuning was on (saved, re-applied after loading when [Lab] KeepLive)

		std::mutex g_liveLock;
		std::atomic<bool> g_live{ false };
		std::atomic<std::uint64_t> g_watchGen{ 0 };
		std::atomic<bool> g_watchPending{ false };
		std::atomic<std::int64_t> g_watchPendingSince{ 0 };  // seconds (steady clock), to recover when FSMP never answers
		std::string g_liveRel;
		std::string g_liveStatus = "Not started.";
		std::map<RE::FormID, std::string> g_swapped;  // armor addon -> file it had before NBCPP put the live file on it
		std::deque<Clock::time_point> g_watchReloads;
		std::vector<std::string> g_playerFiles;

		void SetLiveStatus(const std::string& s)
		{
			std::lock_guard l(g_liveLock);
			g_liveStatus = s;
		}

		std::string FileName(const std::string& a_path)
		{
			auto p = a_path.find_last_of("\\/");
			return p == std::string::npos ? a_path : a_path.substr(p + 1);
		}

		// file names only: no folders, no "..", must be .xml
		bool ValidXmlName(const std::string& a_name)
		{
			return !a_name.empty() && a_name.find_first_of("\\/:*?\"<>|") == std::string::npos && a_name.find("..") == std::string::npos &&
			       Util::IEquals(std::filesystem::path(a_name).extension().string(), ".xml");
		}

		bool HasOurMarker(const std::filesystem::path& a_path)
		{
			const auto line = Util::ReadFirstLine(a_path);
			return line.find(kMarker) != std::string::npos || line.find(kUserMarker) != std::string::npos;
		}

		const std::string kGTPrefix = "meshes\\actors\\character\\character assets\\";

		std::string GroupOfGT(const std::string& a_bone)
		{
			const auto l = Util::Lower(a_bone);
			if (l.find("breast") != std::string::npos || l.starts_with("soft_l") || l.starts_with("soft_r") || l.find("smpbrs") != std::string::npos) {
				return "Breasts";
			}
			if (l.find("butt") != std::string::npos) {
				return "Butt";
			}
			if (l.find("clitoral") != std::string::npos || l.find("vagina") != std::string::npos || l.find("pussy") != std::string::npos || l.find("labia") != std::string::npos) {
				return "Vagina";
			}
			if (l.find("belly") != std::string::npos) {
				return "Belly";
			}
			if (l.find("thigh") != std::string::npos) {
				return "Thighs";
			}
			return {};
		}

		std::string GroupOf(const std::string& a_bone)
		{
			if (Util::IContains(a_bone, "Scrot")) {
				return "Scrotum";
			}
			if (Util::IContains(a_bone, "Genitals01")) {
				return "Base";
			}
			for (char d = '2'; d <= '6'; ++d) {
				if (Util::IContains(a_bone, std::string("Genitals0") + d)) {
					return "Shaft";
				}
			}
			return {};
		}

		State DefaultState()
		{
			State s;
			for (auto& g : GroupsFor(s)) {
				s.groups[g] = {};
			}
			s.invertUpDown = Config().labInvertUpDown;
			return s;
		}

		// ---------------------------------------------------------------- tuning
		void AddGroup(const Group& g, bool a_invert, std::map<std::string, Num>& v)
		{
			auto F = [](float x) { return Num{ Mode::Factor, x }; };
			auto A = [](float x) { return Num{ Mode::Absolute, x }; };
			auto changed = [](float x) { return std::fabs(x - 1.0f) > 1e-4f; };
			// "@Lag": constraints to the GenitalsLag bones = how strongly the bone follows the animation
			auto keepLag = [&](const std::string& key) {
				if (!v.count(key + "@Lag")) {
					v[key + "@Lag"] = F(1.0f);
				}
			};
			if (g.lagRange) {
				const float r = std::max(0.0f, *g.lagRange);
				v["jointAngularLowerX@Lag"] = A(-r);
				v["jointAngularUpperX@Lag"] = A(r);
				v["jointAngularLowerZ@Lag"] = A(-r);
				v["jointAngularUpperZ@Lag"] = A(r);
			}
			if (changed(g.mass)) {
				v["mass"] = F(g.mass);
			}
			if (changed(g.inertia)) {
				v["inertia"] = F(g.inertia);
			}
			if (g.gravity) {
				v["gravity"] = A(*g.gravity);
			}
			if (g.bodyDamping) {
				const float d = std::clamp(*g.bodyDamping, 0.0f, 0.99f);
				v["linearDamping"] = A(d);
				v["angularDamping"] = A(d);
			}
			if (changed(g.follow)) {
				v["jointAngularStiffness@Lag"] = F(g.follow);
			}
			if (changed(g.stiffness)) {
				v["jointAngularStiffness"] = F(g.stiffness);
				keepLag("jointAngularStiffness");
			}
			if (changed(g.damping)) {
				v["jointAngularDamping"] = F(g.damping);
			}
			// +X = up in the usual schlong setup (InvertUpDown for meshes where it is the other way round)
			if (g.up) {
				const float u = *g.up;  // may be negative: SPS roots sit fully below neutral (e.g. -0.92..-0.26)
				a_invert ? (v["jointAngularLowerX"] = A(-u)) : (v["jointAngularUpperX"] = A(u));
				keepLag(a_invert ? "jointAngularLowerX" : "jointAngularUpperX");
			}
			if (g.down) {
				const float d = *g.down;
				a_invert ? (v["jointAngularUpperX"] = A(d)) : (v["jointAngularLowerX"] = A(-d));
				keepLag(a_invert ? "jointAngularUpperX" : "jointAngularLowerX");
			}
			if (g.side) {
				const float s = std::max(0.0f, *g.side);
				v["jointAngularLowerZ"] = A(-s);
				v["jointAngularUpperZ"] = A(s);
				keepLag("jointAngularLowerZ");
				keepLag("jointAngularUpperZ");
			}
			if (g.rest) {
				v["jointAngularRestX"] = A(a_invert ? -*g.rest : *g.rest);
				keepLag("jointAngularRestX");
			}
		}

		// ---------------------------------------------------------------- saved settings (ini)
		std::string Opt(const std::optional<float>& o)
		{
			return o ? Util::FormatFloat(*o) : std::string{};
		}

		std::string ToIni(const State& s, bool a_live)
		{
			std::ostringstream out;
			out << "; " << kUserMarker << " - NBCPP SMP Editor settings. Empty value = keep the value of the file.\n";
			out << "[Lab]\n";
			out << "File = " << s.file << "\n";
			out << "Base = " << s.base << "\n";
			out << "NoSelfCollision = " << (s.noSelfCollision ? "true" : "false") << "\n";
			std::string tags;
			for (auto& t : s.selfTags) {
				tags += (tags.empty() ? "" : ", ") + t;
			}
			out << "SelfTags = " << tags << "\n";
			out << "CollisionOff = " << (s.collisionOff ? "true" : "false") << "\n";
			out << "InvertUpDown = " << (s.invertUpDown ? "true" : "false") << "\n";
			out << "BakeBoth = " << (s.bakeBoth ? "true" : "false") << "\n";
			out << "LiveOn = " << (a_live ? "true" : "false") << "\n";
			out << "Profile = " << s.profile << "\n";
			out << "GTIgnoreSchlong = " << (s.gtIgnoreSchlong ? "true" : "false") << "\n";
			for (auto& g : GroupsFor(s)) {
				Group grp;
				if (auto it = s.groups.find(g); it != s.groups.end()) {
					grp = it->second;
				}
				out << "\n[" << g << "]\n";
				out << "Mass = " << Util::FormatFloat(grp.mass) << "\n";
				out << "Inertia = " << Util::FormatFloat(grp.inertia) << "\n";
				out << "Stiffness = " << Util::FormatFloat(grp.stiffness) << "\n";
				out << "Follow = " << Util::FormatFloat(grp.follow) << "\n";
				out << "Damping = " << Util::FormatFloat(grp.damping) << "\n";
				out << "Gravity = " << Opt(grp.gravity) << "\n";
				out << "BodyDamping = " << Opt(grp.bodyDamping) << "\n";
				out << "Up = " << Opt(grp.up) << "\n";
				out << "Down = " << Opt(grp.down) << "\n";
				out << "Side = " << Opt(grp.side) << "\n";
				out << "Rest = " << Opt(grp.rest) << "\n";
				out << "LagRange = " << Opt(grp.lagRange) << "\n";
			}
			out << "\n[Expert]\n; bone (or part of its name, * = every schlong bone) . parameter [@part of bodyB] = value (0.5 / x1.2 / +=0.1)\n";
			for (auto& [bone, params] : s.expert) {
				for (auto& [p, n] : params) {
					out << bone << "." << p << " = " << Resolve::FormatNum(n) << "\n";
				}
			}
			return out.str();
		}

		bool FromIni(const std::filesystem::path& a_path, State& s, bool* a_live)
		{
			bool opened = false;
			auto entries = Util::ParseIni(a_path, &opened);
			if (!opened) {
				return false;
			}
			s = DefaultState();
			auto opt = [](const std::string& v) -> std::optional<float> {
				float x{};
				if (Util::Trim(v).empty() || !Util::ParseFloat(Util::Trim(v), x)) {
					return std::nullopt;
				}
				return x;
			};
			auto fac = [](const std::string& v, float def) {
				float x{};
				return Util::ParseFloat(Util::Trim(v), x) ? std::clamp(x, 0.0f, 100.0f) : def;
			};
			for (auto& e : entries) {
				const auto& k = e.key;
				if (Util::IEquals(e.section, "Lab")) {
					if (Util::IEquals(k, "File") && ValidXmlName(Util::Trim(e.value))) s.file = Util::Trim(e.value);
					else if (Util::IEquals(k, "Base")) s.base = ValidXmlName(Util::Trim(e.value)) ? Util::Trim(e.value) : std::string{};
					else if (Util::IEquals(k, "NoSelfCollision")) s.noSelfCollision = Util::ParseBool(e.value, false);
					else if (Util::IEquals(k, "SelfTags")) s.selfTags = Util::SplitList(e.value);
					else if (Util::IEquals(k, "CollisionOff")) s.collisionOff = Util::ParseBool(e.value, false);
					else if (Util::IEquals(k, "InvertUpDown")) s.invertUpDown = Util::ParseBool(e.value, false);
					else if (Util::IEquals(k, "BakeBoth")) s.bakeBoth = Util::ParseBool(e.value, true);
					else if (Util::IEquals(k, "LiveOn") && a_live) *a_live = Util::ParseBool(e.value, false);
					else if (Util::IEquals(k, "Profile")) s.profile = Util::IEquals(Util::Trim(e.value), "GT") ? "GT" : "Schlong";
					else if (Util::IEquals(k, "GTIgnoreSchlong")) s.gtIgnoreSchlong = Util::ParseBool(e.value, false);
				} else if (Util::IEquals(e.section, "Expert")) {
					// "NPC Genitals03.jointAngularStiffness@Lag" : bone = up to the last '.' before the parameter
					auto dot = k.rfind('.');
					Num n;
					if (dot == std::string::npos || dot == 0 || !Resolve::ParseNum(Util::Trim(e.value), n)) {
						continue;
					}
					s.expert[Util::Trim(k.substr(0, dot))][Util::Trim(k.substr(dot + 1))] = n;
				} else {
					std::string groupName;
					for (auto g : kGroups) {
						if (Util::IEquals(e.section, g)) groupName = g;
					}
					for (auto g : kGTGroups) {
						if (Util::IEquals(e.section, g)) groupName = g;
					}
					if (groupName.empty()) {
						continue;
					}
					auto& g = s.groups[groupName];
					if (Util::IEquals(k, "Mass")) g.mass = fac(e.value, 1.0f);
					else if (Util::IEquals(k, "Inertia")) g.inertia = fac(e.value, 1.0f);
					else if (Util::IEquals(k, "Stiffness")) g.stiffness = fac(e.value, 1.0f);
					else if (Util::IEquals(k, "Follow")) g.follow = fac(e.value, 1.0f);
					else if (Util::IEquals(k, "Damping")) g.damping = fac(e.value, 1.0f);
					else if (Util::IEquals(k, "Gravity")) g.gravity = opt(e.value);
					else if (Util::IEquals(k, "BodyDamping")) g.bodyDamping = opt(e.value);
					else if (Util::IEquals(k, "Up")) g.up = opt(e.value);
					else if (Util::IEquals(k, "Down")) g.down = opt(e.value);
					else if (Util::IEquals(k, "Side")) g.side = opt(e.value);
					else if (Util::IEquals(k, "Rest")) g.rest = opt(e.value);
					else if (Util::IEquals(k, "LagRange")) g.lagRange = opt(e.value);
				}
			}
			return true;
		}

		void SaveCurrentNow()
		{
			State s;
			bool live = false;
			{
				std::lock_guard l(g_lock);
				s = g_state;
				live = g_wantLive;
			}
			const auto path = kLabDir / "_current.ini";
			std::string err;
			if (Util::IsOursOrMissing(path, kUserMarker) && !Util::WriteTextAtomic(path, ToIni(s, live), err)) {
				Log::Issue(Log::Code::E003_WriteFailed, "SmpLab/_current.ini: " + err);
			}
		}

		void SaveCurrentSoon()
		{
			Scheduler::Schedule("lab:save", 1.0f, []() { SaveCurrentNow(); });
		}

		void SetWantLive(bool a_on)
		{
			{
				std::lock_guard l(g_lock);
				g_wantLive = a_on;
			}
			SaveCurrentSoon();
		}

		// ---------------------------------------------------------------- live
		void ReloadFile(RE::FormID a_arma, const std::string& a_path, std::function<void(bool)> a_done)
		{
			RE::Actor* actor = RE::PlayerCharacter::GetSingleton();
			RE::TESObjectARMA* arma = RE::TESForm::LookupByID<RE::TESObjectARMA>(a_arma);
			if (!actor || !arma) {
				a_done(false);
				return;
			}
			auto args = RE::MakeFunctionArguments(std::move(actor), std::move(arma), RE::BSFixedString(a_path), false, Log::DebugEnabled());
			if (!Papyrus::Call("DynamicHDT", "ReloadPhysicsFile", args, [a_done](const RE::BSScript::Variable& r) {
					a_done(r.IsBool() && r.GetBool());
				})) {
				a_done(false);
			}
		}

		void RememberPlayerFiles(const std::vector<SMP::PhysicsFile>& a_files)
		{
			std::vector<std::string> names;
			for (auto& f : a_files) {
				names.push_back(f.armorAddon + ": " + f.file);
			}
			std::lock_guard l(g_liveLock);
			g_playerFiles = std::move(names);
		}

		bool IsTargetName(const State& s, const std::string& a_fileName)
		{
			if (Util::IEquals(a_fileName, s.file)) {
				return true;
			}
			const auto sib = SiblingName(s.file);
			return s.bakeBoth && !sib.empty() && Util::IEquals(a_fileName, sib);
		}

		// Puts the live file on every item of your character that uses the target file (or an older live file).
		void PutLiveOnPlayer(const std::string& a_rel, bool a_fromWatchdog)
		{
			auto pc = RE::PlayerCharacter::GetSingleton();
			if (!pc || !pc->Is3DLoaded()) {
				SetLiveStatus("Your character is not loaded yet.");
				g_watchPending = false;
				return;
			}
			const State s = Get();
			SMP::QueryPhysicsFiles(pc, [a_rel, a_fromWatchdog, s](std::vector<SMP::PhysicsFile> files) {
				RememberPlayerFiles(files);
				g_watchPending = false;
				if (!g_live) {
					return;
				}
				int swapping = 0;
				std::string uses;
				for (auto& f : files) {
					const bool isLive = Util::IStartsWith(f.file, kLivePrefix);
					if (Util::IEquals(f.file, a_rel)) {
						++swapping;  // already on
						SetLiveStatus(std::format("LIVE on your character: {} (tuned {}).", FileName(a_rel), s.file));
						continue;
					}
					if (!isLive && !IsTargetName(s, FileName(f.file))) {
						continue;
					}
					if (a_fromWatchdog) {
						// another mod (SPS) put its own file back: count, stop when it keeps fighting
						std::lock_guard l(g_liveLock);
						const auto now = Clock::now();
						g_watchReloads.push_back(now);
						while (!g_watchReloads.empty() && now - g_watchReloads.front() > std::chrono::seconds(60)) {
							g_watchReloads.pop_front();
						}
						if (g_watchReloads.size() > 8) {
							g_live = false;
							++g_watchGen;
							g_liveStatus = "STOPPED: another mod (Schlong Physics Swapper?) switched the file back more than 8 times in a minute. "
							               "Live tuning cannot win against it - use 'Bake' instead (works for SPS and every NPC).";
							Log::Issue(Log::Code::W115_LabPingPong, "SMP Editor: " + s.file + " keeps being switched back on your character - live tuning stopped (use Bake)");
							return;
						}
					}
					{
						std::lock_guard l(g_liveLock);
						if (!isLive) {
							g_swapped[f.armaId] = f.file;
						} else if (!g_swapped.count(f.armaId)) {
							g_swapped[f.armaId] = FsmpPrefix(s) + s.file;
						}
					}
					++swapping;
					uses = f.file;
					ReloadFile(f.armaId, a_rel, [a_rel, s](bool ok) {
						if (ok) {
							SetLiveStatus(std::format("LIVE on your character: {} (tuned {}). Changes show after closing the menu.", FileName(a_rel), s.file));
							Log::Debug("SMP Editor: player now uses " + a_rel);
						} else {
							SetLiveStatus("FSMP refused the live file - see NBCPP.log (try another base).");
							Log::Issue(Log::Code::E009_SMPReloadFailed, "SMP Editor: player -> " + a_rel);
						}
					});
				}
				if (swapping == 0 && !a_fromWatchdog) {
					SetLiveStatus(std::format("Waiting: your character does not use {} right now (erect = CBPC, or another file). "
											  "It is put on as soon as the file is used again.", s.file));
				}
			});
		}

		void Watch(std::uint64_t a_gen);

		void ScheduleWatch(std::uint64_t a_gen)
		{
			Scheduler::Schedule("lab:watch", 2.0f, [a_gen]() { Watch(a_gen); });
		}

		void Watch(std::uint64_t a_gen)
		{
			if (!g_live || a_gen != g_watchGen) {
				return;
			}
			const auto nowS = std::chrono::duration_cast<std::chrono::seconds>(Clock::now().time_since_epoch()).count();
			if (g_watchPending && nowS - g_watchPendingSince > 20) {
				g_watchPending = false;  // no answer for 20 s (menu open a long time / VM busy): ask again
			}
			if (Config().labWatchdog && !g_watchPending.exchange(true)) {
				g_watchPendingSince = nowS;
				std::string rel;
				{
					std::lock_guard l(g_liveLock);
					rel = g_liveRel;
				}
				PutLiveOnPlayer(rel, true);
			}
			ScheduleWatch(a_gen);
		}

		void CleanLiveDir(const std::string& a_keep1, const std::string& a_keep2)
		{
			std::error_code ec;
			std::vector<std::filesystem::path> old;
			for (std::filesystem::directory_iterator it(kLiveDir, ec), end; !ec && it != end; it.increment(ec)) {
				const auto name = it->path().filename().string();
				if (it->is_regular_file() && !Util::IEquals(name, a_keep1) && !Util::IEquals(name, a_keep2) &&
					Util::IEquals(it->path().extension().string(), ".xml") && Util::ReadFirstLine(it->path()).find(kMarker) != std::string::npos) {
					old.push_back(it->path());
				}
			}
			for (auto& p : old) {
				std::error_code rec;
				std::filesystem::remove(p, rec);
			}
		}

		void ApplyLiveNow()
		{
			const State s = Get();
			auto b = Build(s);
			if (!b.error.empty()) {
				SetLiveStatus("Not applied: " + b.error);
				Log::Issue(Log::Code::E022_LabBuild, s.file + ": " + b.error);
				return;
			}
			auto stem = Util::SafeName(std::filesystem::path(s.file).stem().string());
			const auto fname = std::format("{}_{:016X}.xml", stem.empty() ? "lab" : stem, Util::Fnv1a(b.text));
			const auto disk = kLiveDir / fname;
			const auto text = SmpXml::MarkCopy(b.text, std::format("{} - SMP Editor live file for {} from {} (temporary, removed automatically)", kMarker, s.file, b.baseName));
			std::string err;
			std::error_code ec;
			std::filesystem::create_directories(kLiveDir, ec);
			if (!Util::IsOursOrMissing(disk, kMarker) || !Util::WriteTextAtomic(disk, text, err)) {
				SetLiveStatus("Cannot write the live file: " + err);
				Log::Issue(Log::Code::E003_WriteFailed, disk.string() + " " + err);
				return;
			}
			const auto rel = kLivePrefix + fname;
			std::string previous;
			{
				std::lock_guard l(g_liveLock);
				previous = FileName(g_liveRel);
				g_liveRel = rel;
				g_watchReloads.clear();
			}
			CleanLiveDir(fname, previous);
			g_live = true;
			const auto gen = ++g_watchGen;
			SetWantLive(true);
			std::string note;
			if (Env::SPSLoaded() && Util::IContains(s.file, "Genitals") && b.gens < 6) {
				note = std::format(" Warning: only {}/6 Genitals bones move - SPS will report 'SMP not proven'.", b.gens);
			}
			SetLiveStatus("Putting it on your character..." + note);
			g_watchPending = true;
			g_watchPendingSince = std::chrono::duration_cast<std::chrono::seconds>(Clock::now().time_since_epoch()).count();
			PutLiveOnPlayer(rel, false);
			ScheduleWatch(gen);
		}

		std::string Now()
		{
			auto t = std::time(nullptr);
			std::tm tm{};
			localtime_s(&tm, &t);
			char buf[32];
			std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M", &tm);
			return buf;
		}

		std::filesystem::path OutputHdtDir()
		{
			return std::filesystem::path(Config().outputFolder) / "SKSE" / "Plugins" / "hdtSkinnedMeshConfigs";
		}

		std::filesystem::path OutputGTDir()
		{
			return std::filesystem::path(Config().outputFolder) / "meshes" / "actors" / "character" / "character assets";
		}

		struct BakeEntry
		{
			std::string name, hash, base;
			bool gt{ false };
		};

		std::vector<BakeEntry> ReadRecord(const std::filesystem::path& a_path)
		{
			std::vector<BakeEntry> out;
			std::ifstream f(a_path);
			std::string line;
			while (std::getline(f, line)) {
				line = Util::Trim(line);
				if (line.empty() || line[0] == '#') {
					continue;
				}
				std::vector<std::string> parts;
				std::size_t start = 0;
				for (;;) {
					auto bar = line.find('|', start);
					parts.push_back(line.substr(start, bar == std::string::npos ? std::string::npos : bar - start));
					if (bar == std::string::npos) {
						break;
					}
					start = bar + 1;
				}
				BakeEntry e;
				e.name = parts[0];
				e.hash = parts.size() > 1 ? parts[1] : "";
				e.base = parts.size() > 2 ? parts[2] : "";
				e.gt = parts.size() > 3 && Util::IEquals(parts[3], "gt");
				if (ValidXmlName(e.name)) {
					out.push_back(e);
				}
			}
			return out;
		}

		std::filesystem::path BakeRecord()
		{
			return std::filesystem::path(Config().outputFolder) / "SKSE" / "Plugins" / "NBCPP" / "Baked.txt";
		}
	}

	// ==================================================================== public

	bool IsGT(const State& a_state)
	{
		return Util::IEquals(a_state.profile, "GT");
	}

	std::vector<std::string> GroupsFor(const State& a_state)
	{
		std::vector<std::string> out;
		if (IsGT(a_state)) {
			for (auto g : kGTGroups) {
				out.emplace_back(g);
			}
		} else {
			for (auto g : kGroups) {
				out.emplace_back(g);
			}
		}
		return out;
	}

	std::filesystem::path GameDir(const State& a_state)
	{
		return IsGT(a_state) ? std::filesystem::path("Data") / "meshes" / "actors" / "character" / "character assets" : kHdtDir;
	}

	std::string FsmpPrefix(const State& a_state)
	{
		return IsGT(a_state) ? kGTPrefix : kHdtPrefix;
	}

	std::vector<std::string> FileChoices(const State& a_state)
	{
		if (IsGT(a_state)) {
			return GT::PresetFiles();
		}
		std::vector<std::string> out;
		for (auto& c : Diag::CheckSmpFiles()) {
			if (c.found) {
				out.push_back(c.name);
			}
		}
		if (out.empty()) {
			out = { "MaleGenitalsSoft.xml", "MaleGenitals.xml" };
		}
		return out;
	}

	State Get()
	{
		std::lock_guard l(g_lock);
		return g_state;
	}

	std::string Signature(const State& a_state)
	{
		return ToIni(a_state, false);
	}

	void Set(const State& a_state)
	{
		{
			std::lock_guard l(g_lock);
			g_state = a_state;
			for (auto& g : GroupsFor(g_state)) {
				g_state.groups.try_emplace(g);
			}
		}
		SaveCurrentSoon();
	}

	std::string SiblingName(const std::string& a_file)
	{
		if (Util::IEquals(a_file, "MaleGenitalsSoft.xml")) {
			return "MaleGenitals.xml";
		}
		if (Util::IEquals(a_file, "MaleGenitals.xml")) {
			return "MaleGenitalsSoft.xml";
		}
		return {};
	}

	SmpXml::TuningFor MakeTuning(const State& a_state)
	{
		return [a_state](const std::string& a_bone, SmpXml::BoneTuning& a_out) {
			bool any = false;
			const auto group = IsGT(a_state) ? GroupOfGT(a_bone) : GroupOf(a_bone);
			if (!group.empty()) {
				if (auto it = a_state.groups.find(group); it != a_state.groups.end() && !it->second.Neutral()) {
					AddGroup(it->second, a_state.invertUpDown, a_out.values);
					any = true;
				}
			}
			// expert values win over the sliders; "*" = every schlong bone, otherwise part of the bone name
			for (auto& [sel, params] : a_state.expert) {
				if (sel == "*" ? !group.empty() : Util::IContains(a_bone, sel)) {
					for (auto& [p, n] : params) {
						a_out.values[p] = n;
					}
					any = any || !params.empty();
				}
			}
			return any;
		};
	}

	bool ReadBase(const State& a_state, std::string& a_text, std::string& a_name, std::string& a_err)
	{
		if (!ValidXmlName(a_state.file)) {
			a_err = "invalid file name '" + a_state.file + "'";
			return false;
		}
		if (!a_state.base.empty()) {
			if (!ValidXmlName(a_state.base)) {
				a_err = "invalid base name '" + a_state.base + "'";
				return false;
			}
			a_name = "SmpBases\\" + a_state.base;
			if (!Util::ReadText(kSmpBasesDir / a_state.base, a_text)) {
				a_err = "base file NBCPP\\SmpBases\\" + a_state.base + " not found";
				return false;
			}
			return true;
		}
		a_name = "game file " + a_state.file;
		if (!Util::ReadText(GameDir(a_state) / a_state.file, a_text)) {
			a_err = FsmpPrefix(a_state) + a_state.file + " not found as a loose file";
			return false;
		}
		const auto first = a_text.substr(0, std::min<std::size_t>(a_text.size(), 400));
		if (first.find(kMarker) != std::string::npos) {
			a_err = "the game's " + a_state.file + " is a file NBCPP baked (your output folder wins). Choose a base under 'Start from' "
			        "(your original was saved to SmpBases when you baked) - otherwise the tuning would be applied twice.";
			return false;
		}
		return true;
	}

	Built Build(const State& a_state)
	{
		Built b;
		std::string text;
		if (!ReadBase(a_state, text, b.baseName, b.error)) {
			return b;
		}
		if (IsGT(a_state)) {
			static const char* kBodyTags[] = { "brs", "vagina", "butt", "belly" };
			for (auto tag : kBodyTags) {
				int ch = 0;
				if (a_state.collisionOff) {
					text = SmpXml::EditShapes(text, tag, {}, true, ch);
				} else if (a_state.gtIgnoreSchlong) {
					text = SmpXml::EditShapes(text, tag, { "Genitals" }, false, ch);
				}
				b.shapes += ch;
			}
		} else if (a_state.collisionOff) {
			int ch = 0;
			text = SmpXml::EditShapes(text, "Genitals", {}, true, ch);
			b.shapes += ch;
		} else if (a_state.noSelfCollision && !a_state.selfTags.empty()) {
			int ch = 0;
			text = SmpXml::EditShapes(text, "Genitals", a_state.selfTags, false, ch);
			b.shapes += ch;
		}
		auto r = SmpXml::Adjust(text, MakeTuning(a_state));
		if (!r.error.empty()) {
			b.error = r.error;
			return b;
		}
		b.bones = r.bones;
		b.constraints = r.constraints;
		b.text = std::move(r.text);
		b.info = SmpXml::Read(b.text);
		b.gens = Diag::GenitalDynamicCount(b.info);
		for (auto& f : Diag::AnalyzeXml(b.info, a_state.file)) {
			if (f.level >= Diag::Level::Warn) {
				b.warnings.push_back(f.text);
			}
		}
		return b;
	}

	std::vector<std::string> Bases()
	{
		std::vector<std::string> out;
		std::error_code ec;
		for (std::filesystem::directory_iterator it(kSmpBasesDir, ec), end; !ec && it != end; it.increment(ec)) {
			if (it->is_regular_file() && Util::IEquals(it->path().extension().string(), ".xml")) {
				out.push_back(it->path().filename().string());
			}
		}
		std::sort(out.begin(), out.end());
		return out;
	}

	std::string SaveGameFileAsBase(const std::string& a_file, bool a_gt)
	{
		if (!ValidXmlName(a_file)) {
			return {};
		}
		State probe;
		probe.profile = a_gt ? "GT" : "Schlong";
		std::string text;
		if (!Util::ReadText(GameDir(probe) / a_file, text)) {
			Log::Issue(Log::Code::E008_SMPFileMissing, "SMP Editor: " + FsmpPrefix(probe) + a_file + " not found as a loose file");
			return {};
		}
		if (text.substr(0, std::min<std::size_t>(text.size(), 400)).find(kMarker) != std::string::npos) {
			return {};  // already an NBCPP file, not an original
		}
		const auto stem = Util::SafeName(std::filesystem::path(a_file).stem().string());
		const auto name = std::format("{}_original_{:08X}.xml", stem, static_cast<std::uint32_t>(Util::Fnv1a(text)));
		const auto path = kSmpBasesDir / name;
		std::error_code ec;
		if (std::filesystem::exists(path, ec)) {
			return name;  // same content saved before
		}
		std::filesystem::create_directories(kSmpBasesDir, ec);
		std::string err;
		if (!Util::WriteTextAtomic(path, SmpXml::MarkCopy(text, std::format("{} - copy of your {} ({}), start file for the SMP Editor", kUserMarker, a_file, Now())), err)) {
			Log::Issue(Log::Code::E003_WriteFailed, path.string() + " " + err);
			return {};
		}
		Log::Info("SMP Editor: saved " + a_file + " as base " + name);
		return name;
	}

	std::string ApplyLive(float a_delaySeconds)
	{
		Scheduler::Schedule("lab:apply", a_delaySeconds, []() { ApplyLiveNow(); });
		return "Applying to your character - close the menu, the game must run to see it.";
	}

	std::string StopLive()
	{
		g_live = false;
		++g_watchGen;
		SetWantLive(false);
		Scheduler::Schedule("lab:stop", 0.0f, []() {
			auto pc = RE::PlayerCharacter::GetSingleton();
			if (!pc || !pc->Is3DLoaded()) {
				SetLiveStatus("Stopped.");
				return;
			}
			const State s = Get();
			SMP::QueryPhysicsFiles(pc, [s](std::vector<SMP::PhysicsFile> files) {
				RememberPlayerFiles(files);
				int restored = 0;
				for (auto& f : files) {
					if (!Util::IStartsWith(f.file, kLivePrefix)) {
						continue;
					}
					std::string original;
					{
						std::lock_guard l(g_liveLock);
						auto it = g_swapped.find(f.armaId);
						original = it != g_swapped.end() ? it->second : FsmpPrefix(s) + s.file;
						g_swapped.erase(f.armaId);
					}
					++restored;
					ReloadFile(f.armaId, original, [original](bool ok) {
						if (!ok) {
							Log::Issue(Log::Code::E009_SMPReloadFailed, "SMP Editor stop: player -> " + original);
						}
					});
				}
				SetLiveStatus(restored ? std::format("Stopped - original file back on your character ({} item(s)).", restored) : "Stopped.");
			});
		});
		return "Stopping live tuning...";
	}

	bool LiveActive()
	{
		return g_live;
	}

	std::string LiveStatus()
	{
		std::lock_guard l(g_liveLock);
		return g_liveStatus;
	}

	std::vector<std::string> PlayerFiles()
	{
		std::lock_guard l(g_liveLock);
		return g_playerFiles;
	}

	void RefreshPlayerFiles()
	{
		Scheduler::Schedule("lab:files", 0.0f, []() {
			if (auto pc = RE::PlayerCharacter::GetSingleton(); pc && pc->Is3DLoaded()) {
				SMP::QueryPhysicsFiles(pc, [](std::vector<SMP::PhysicsFile> files) { RememberPlayerFiles(files); });
			}
		});
	}

	// ---------------------------------------------------------------- bake
	std::string OutputFolderProblem()
	{
		const auto folder = Util::Trim(Config().outputFolder);
		if (folder.empty()) {
			return "No output folder set. Make an empty mod in MO2 (e.g. 'NBCPP Output'), put it at the BOTTOM of the left list, "
			       "and paste its full path below (MO2: right-click the mod > Open in Explorer, copy the address).";
		}
		const std::filesystem::path p(folder);
		std::error_code ec;
		if (!p.is_absolute()) {
			return "The output folder must be a full path, like S:\\MO2portable\\mods\\NBCPP Output";
		}
		if (!std::filesystem::is_directory(p, ec)) {
			return "The output folder does not exist - create the empty mod in MO2 first: " + folder;
		}
		const auto name = Util::Lower(p.filename().string());
		if (name == "mods" || name == "data" || name == "plugins" || name == "skse") {
			return "Choose the folder of ONE empty mod (e.g. ...\\mods\\NBCPP Output), not '" + p.filename().string() + "'.";
		}
		const auto data = std::filesystem::weakly_canonical(std::filesystem::current_path(ec) / "Data", ec);
		const auto mine = std::filesystem::weakly_canonical(p, ec);
		if (!data.empty()) {
			const auto rel = mine.lexically_relative(data);
			if (mine == data || (!rel.empty() && rel.native()[0] != '.')) {
				return "The output folder must not be inside the game's Data folder - use an empty MO2 mod folder.";
			}
		}
		// only NBCPP files (and MO2's meta.ini) may be in it: NBCPP never touches other files
		int seen = 0;
		for (std::filesystem::recursive_directory_iterator it(p, ec), end; !ec && it != end && seen < 500; it.increment(ec), ++seen) {
			if (it->is_directory()) {
				// NBCPP's own backup / profile / export archive folders (each backup has its own marked manifest)
				const auto dn = Util::Lower(it->path().filename().string());
				if (it.depth() == 0 && (dn == "nbcpp_backups" || dn == "nbcpp_profiles" || dn == "nbcpp_exports")) {
					it.disable_recursion_pending();
				}
				continue;
			}
			if (!it->is_regular_file()) {
				continue;
			}
			const auto fn = Util::Lower(it->path().filename().string());
			if (fn == "meta.ini" || HasOurMarker(it->path())) {
				continue;
			}
			return "The output folder contains files that are not from NBCPP (" + it->path().filename().string() +
			       ") - use a separate EMPTY mod folder, NBCPP never writes into other mods.";
		}
		return {};
	}

	std::string Bake()
	{
		std::string msg;
		NBCPP_TRY_BEGIN
		if (auto problem = OutputFolderProblem(); !problem.empty()) {
			Log::Issue(Log::Code::E021_OutputFolder, problem);
			return problem;
		}
		State s = Get();
		auto b = Build(s);
		if (!b.error.empty()) {
			Log::Issue(Log::Code::E022_LabBuild, s.file + ": " + b.error);
			return "Not baked: " + b.error;
		}
		if (s.base.empty()) {
			// keep your original as the base, so the next bake does not stack on the baked file
			if (auto saved = SaveGameFileAsBase(s.file, IsGT(s)); !saved.empty()) {
				s.base = saved;
				Set(s);
			}
		}
		std::vector<std::string> names{ s.file };
		if (s.bakeBoth) {
			if (auto sib = SiblingName(s.file); !sib.empty()) {
				names.push_back(sib);
			}
		}
		const bool gt = IsGT(s);
		const auto dir = gt ? OutputGTDir() : OutputHdtDir();
		std::error_code ec;
		std::filesystem::create_directories(dir, ec);
		const auto text = SmpXml::MarkCopy(b.text, std::format("{} - baked by the NBCPP SMP Editor from {} on {}. Remove: NBCPP menu > SMP Editor > Remove baked files", kMarker, b.baseName, Now()));
		// keep earlier bakes (other files / the other profile) in the record
		auto entries = ReadRecord(BakeRecord());
		std::erase_if(entries, [&](const BakeEntry& e) {
			return e.gt == gt && std::any_of(names.begin(), names.end(), [&](const std::string& n) { return Util::IEquals(n, e.name); });
		});
		int written = 0;
		std::string names2;
		for (auto& n : names) {
			const auto out = dir / n;
			std::string err;
			if (!Util::IsOursOrMissing(out, kMarker)) {
				Log::Issue(Log::Code::E002_FileNotOwned, out.string() + " is not an NBCPP file - left alone");
				continue;
			}
			if (!Util::WriteTextAtomic(out, text, err)) {
				Log::Issue(Log::Code::E003_WriteFailed, out.string() + " " + err);
				continue;
			}
			entries.push_back({ n, std::format("{:016X}", Util::Fnv1a(text)), b.baseName, gt });
			++written;
			names2 += (names2.empty() ? "" : " + ") + n;
		}
		std::ostringstream record;
		record << "# " << kMarker << " - files the NBCPP SMP Editor baked into this folder (name|hash|base|folder)\n";
		for (auto& e : entries) {
			record << e.name << "|" << e.hash << "|" << e.base << "|" << (e.gt ? "gt" : "smp") << "\n";
		}
		std::string err;
		std::filesystem::create_directories(BakeRecord().parent_path(), ec);
		Util::WriteTextAtomic(BakeRecord(), record.str(), err);
		Log::Info(std::format("SMP Editor: baked {} into {}", names2, Config().outputFolder));
		msg = written ? std::format("Baked {} into your output folder. RESTART the game to use it (MO2 sees new files only after a restart); "
		                            "'NBCPP Output' must be at the bottom of MO2's left list.", names2) :
		                "Nothing baked - see NBCPP.log.";
		if (!b.warnings.empty()) {
			msg += " Check: " + b.warnings.front();
		}
		if (written) {
			Backup::Request(Backup::Trigger::Bake, "SMP Editor bake " + names2);
		}
		NBCPP_TRY_END("Lab::Bake")
		return msg.empty() ? "Bake failed - see NBCPP.log" : msg;
	}

	std::string RemoveBaked()
	{
		if (Util::Trim(Config().outputFolder).empty()) {
			return "No output folder set.";
		}
		int removed = 0, kept = 0;
		std::error_code ec;
		std::vector<std::filesystem::path> files;
		for (const auto& dir : { OutputHdtDir(), OutputGTDir() }) {
			std::error_code dec;
			for (std::filesystem::directory_iterator it(dir, dec), end; !dec && it != end; it.increment(dec)) {
				if (it->is_regular_file()) {
					files.push_back(it->path());
				}
			}
		}
		for (auto& p : files) {
			if (Util::ReadFirstLine(p).find(kMarker) == std::string::npos) {
				++kept;
				continue;
			}
			std::error_code rec;
			if (std::filesystem::remove(p, rec)) {
				++removed;
			}
		}
		if (Util::ReadFirstLine(BakeRecord()).find(kMarker) != std::string::npos) {
			std::filesystem::remove(BakeRecord(), ec);
		}
		Log::Info(std::format("SMP Editor: removed {} baked file(s)", removed));
		return std::format("Removed {} baked file(s){}. Restart the game to use your normal files again.", removed, kept ? std::format(" ({} other file(s) left alone)", kept) : "");
	}

	std::vector<std::string> BakeStatus()
	{
		std::vector<std::string> out;
		if (Util::Trim(Config().outputFolder).empty()) {
			return out;
		}
		for (auto& e : ReadRecord(BakeRecord())) {
			const auto& name = e.name;
			const auto baked = (e.gt ? OutputGTDir() : OutputHdtDir()) / name;
			std::string bakedText, gameText;
			if (!Util::ReadText(baked, bakedText)) {
				out.push_back(name + ": baked file missing");
				continue;
			}
			State probe;
			probe.profile = e.gt ? "GT" : "Schlong";
			Util::ReadText(GameDir(probe) / name, gameText);
			std::error_code ec;
			const auto when = std::filesystem::last_write_time(baked, ec);
			if (gameText == bakedText) {
				out.push_back(name + ": ACTIVE - the game uses the baked file");
			} else if (!ec && when > g_sessionStart) {
				out.push_back(name + ": baked during this session - active after restarting the game");
			} else {
				out.push_back(name + ": NOT WINNING - the game uses another mod's file. Put 'NBCPP Output' at the bottom of MO2's left list (Conflicts tab shows the winner).");
			}
		}
		return out;
	}

	// ---------------------------------------------------------------- saved lab settings
	std::vector<std::string> SavedNames()
	{
		std::vector<std::string> out;
		std::error_code ec;
		for (std::filesystem::directory_iterator it(kLabDir, ec), end; !ec && it != end; it.increment(ec)) {
			const auto stem = it->path().stem().string();
			if (it->is_regular_file() && Util::IEquals(it->path().extension().string(), ".ini") && !stem.starts_with("_")) {
				out.push_back(stem);
			}
		}
		std::sort(out.begin(), out.end());
		return out;
	}

	bool SaveAs(const std::string& a_name, std::string& a_msg)
	{
		const auto name = Util::SafeName(a_name);
		if (name.empty() || name.starts_with("_")) {
			a_msg = "Enter a name (letters, digits, - and _).";
			return false;
		}
		const auto path = kLabDir / (name + ".ini");
		if (!Util::IsOursOrMissing(path, kUserMarker)) {
			a_msg = path.filename().string() + " exists and is not an NBCPP file.";
			return false;
		}
		std::error_code ec;
		std::filesystem::create_directories(kLabDir, ec);
		std::string err;
		if (!Util::WriteTextAtomic(path, ToIni(Get(), false), err)) {
			a_msg = "Could not save: " + err;
			return false;
		}
		a_msg = "Saved SMP Editor settings '" + name + "' (NBCPP\\SmpLab - survives updates).";
		return true;
	}

	bool Load(const std::string& a_name, std::string& a_msg)
	{
		State s;
		if (!FromIni(kLabDir / (Util::SafeName(a_name) + ".ini"), s, nullptr)) {
			a_msg = "Not found: " + a_name;
			return false;
		}
		Set(s);
		a_msg = "Loaded '" + a_name + "'" + (g_live ? " - press Apply live to see it." : ".");
		return true;
	}

	void Init()
	{
		NBCPP_TRY_BEGIN
		State s;
		bool live = false;
		if (!FromIni(kLabDir / "_current.ini", s, &live)) {
			s = DefaultState();
			// first start: use the shipped stable schlong file as the base when it is there
			std::error_code ec;
			if (std::filesystem::exists(kSmpBasesDir / "NBCPP_Schlong_Stable_6of6.xml", ec)) {
				s.base = "NBCPP_Schlong_Stable_6of6.xml";
			}
		}
		{
			std::lock_guard l(g_lock);
			g_state = s;
			for (auto& g : GroupsFor(g_state)) {
				g_state.groups.try_emplace(g);
			}
			g_wantLive = live;
		}
		CleanLiveDir({}, {});  // nothing uses old live files at start
		NBCPP_TRY_END("Lab::Init")
	}

	void OnGameLoaded()
	{
		g_live = false;
		++g_watchGen;
		{
			std::lock_guard l(g_liveLock);
			g_swapped.clear();
			g_liveRel.clear();
		}
		bool want = false;
		{
			std::lock_guard l(g_lock);
			want = g_wantLive;
		}
		if (want && Config().labKeepLive && Env::FSMPLoaded()) {
			SetLiveStatus("Re-applying your live tuning in 15 s...");
			Scheduler::Schedule("lab:apply", 15.0f, []() { ApplyLiveNow(); });
		} else {
			SetLiveStatus("Not started.");
		}
	}
}
