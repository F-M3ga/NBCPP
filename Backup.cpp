#include "Backup.h"
#include "Reset.h"
#include "Apply.h"
#include "Config.h"
#include "Data.h"
#include "Distribute.h"
#include "Lab.h"
#include "Log.h"
#include "Notify.h"
#include "Papyrus.h"
#include "Perf.h"
#include "Shape.h"
#include "Util.h"

namespace NBCPP::Backup
{
	namespace
	{
		const std::filesystem::path kBackupIni = kRootDir / "Backup.ini";
		const std::filesystem::path kFallbackDir = kRootDir / "Backups";
		const std::filesystem::path kFallbackProfiles = kRootDir / "Profiles";
		constexpr auto kManifest = "NBCPP_Backup.txt";
		constexpr auto kVersion = "1.7.0";

		std::mutex g_lock;
		Settings g_cfg;
		std::string g_last = "No backup made in this session yet.";
		std::mutex g_runLock;  // one backup at a time
		std::atomic<bool> g_running{ false };

		std::string Bool(bool b) { return b ? "true" : "false"; }

		std::string Hex(std::uint64_t v) { return std::format("{:016X}", v); }

		std::string NowText(bool a_forFolder)
		{
			auto t = std::time(nullptr);
			std::tm tm{};
			localtime_s(&tm, &t);
			return a_forFolder ? std::format("{:04}-{:02}-{:02}_{:02}-{:02}-{:02}", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec) :
			                     std::format("{:04}-{:02}-{:02} {:02}:{:02}:{:02}", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec);
		}

		void SetLast(const std::string& s)
		{
			std::lock_guard l(g_lock);
			g_last = s;
		}

		// NBCPP's own settings files (relative to Data/)
		const char* kSettingsFiles[] = { "Settings.ini", "Shape.ini", "Notify.ini", "Performance.ini", "Distribute.ini", "DistributeActive.ini", "DistributeBody.ini",
			"Integrations.ini", "Reset.ini", "Backup.ini", "EngineOverrides.ini", "Futa.ini", "ManagedNPCs.json", "UserRules.json" };
		const char* kSettingsDirs[] = { "UserPresets", "SmpLab" };
		const char* kGeneratedPrefixes[] = { "cbpconfig_nbcpp_", "cbpcollisionconfig_nbcpp_", "cbpcbounceinterpolationconfig_nbcpp_" };

		std::string RelOf(const std::filesystem::path& a_disk)
		{
			// "Data/SKSE/Plugins/NBCPP/x" -> "SKSE/Plugins/NBCPP/x"
			auto rel = a_disk.lexically_relative(std::filesystem::path("Data")).generic_string();
			return rel;
		}

		std::filesystem::path DiskOf(const std::string& a_rel)
		{
			return std::filesystem::path("Data") / std::filesystem::path(a_rel);
		}

		bool IsKnownJson(const std::string& a_rel)
		{
			const auto l = Util::Lower(a_rel);
			return l == "skse/plugins/nbcpp/managednpcs.json" || l == "skse/plugins/nbcpp/userrules.json";
		}

		bool HasMarker(const std::filesystem::path& a_path)
		{
			const auto line = Util::ReadFirstLine(a_path);
			return line.find(kMarker) != std::string::npos || line.find(kUserMarker) != std::string::npos;
		}

		// what a backup contains: (disk path, category)
		std::vector<std::pair<std::filesystem::path, char>> Collect(bool a_generated)
		{
			std::vector<std::pair<std::filesystem::path, char>> out;
			std::error_code ec;
			for (auto* f : kSettingsFiles) {
				auto p = kRootDir / f;
				if (std::filesystem::is_regular_file(p, ec)) {
					out.push_back({ p, 's' });
				}
			}
			for (auto* d : kSettingsDirs) {
				int n = 0;
				for (std::filesystem::recursive_directory_iterator it(kRootDir / d, ec), end; !ec && it != end && n < 3000; it.increment(ec), ++n) {
					if (it->is_regular_file()) {
						out.push_back({ it->path(), 's' });
					}
				}
				ec.clear();
			}
			if (a_generated) {
				for (std::filesystem::directory_iterator it(kPluginDir, ec), end; !ec && it != end; it.increment(ec)) {
					if (!it->is_regular_file()) {
						continue;
					}
					const auto lower = Util::Lower(it->path().filename().string());
					for (auto* pre : kGeneratedPrefixes) {
						if (lower.starts_with(pre) && Util::ReadFirstLine(it->path()).find(kMarker) != std::string::npos) {
							out.push_back({ it->path(), 'g' });
							break;
						}
					}
				}
			}
			return out;
		}

		std::filesystem::path OutputBase()
		{
			const auto folder = Util::Trim(Config().outputFolder);
			if (folder.empty() || !Lab::OutputFolderProblem().empty()) {
				return {};
			}
			return std::filesystem::path(folder);
		}

		bool ReadManifest(const std::filesystem::path& a_dir, Entry& a_entry, std::vector<FileSig>& a_files)
		{
			std::string text;
			if (!Util::ReadText(a_dir / kManifest, text)) {
				return false;
			}
			if (!ParseManifest(text, a_entry, a_files)) {
				return false;
			}
			a_entry.id = a_dir.filename().string();
			a_entry.dir = a_dir;
			return true;
		}

		std::vector<Entry> ListIn(const std::filesystem::path& a_base)
		{
			std::vector<Entry> out;
			std::error_code ec;
			for (std::filesystem::directory_iterator it(a_base, ec), end; !ec && it != end; it.increment(ec)) {
				if (!it->is_directory()) {
					continue;
				}
				Entry e;
				std::vector<FileSig> files;
				if (ReadManifest(it->path(), e, files)) {
					out.push_back(e);
				}
			}
			std::sort(out.begin(), out.end(), [](const Entry& a, const Entry& b) { return a.id > b.id; });
			return out;
		}

		// copies files into a new folder with a manifest. a_kind backup / profile.
		std::string MakeSnapshot(const std::filesystem::path& a_base, const std::string& a_folder, const std::string& a_kind, const std::string& a_reason, bool a_generated,
			bool a_skipIdentical)
		{
			std::lock_guard run(g_runLock);
			auto files = Collect(a_generated);
			if (files.empty()) {
				return "Nothing to back up yet (no NBCPP settings files).";
			}
			std::vector<FileSig> sigs;
			std::vector<std::string> contents;
			for (auto& [disk, cat] : files) {
				std::string text;
				if (!Util::ReadText(disk, text)) {
					continue;
				}
				FileSig s;
				s.rel = RelOf(disk);
				if (!SafeRel(s.rel)) {
					continue;
				}
				s.hash = Hex(Util::Fnv1a(text));
				s.size = text.size();
				s.cat = cat;
				sigs.push_back(s);
				contents.push_back(std::move(text));
			}
			const auto total = TotalHash(sigs);
			if (a_skipIdentical) {
				auto list = ListIn(a_base);
				for (auto& e : list) {
					if (e.kind == a_kind) {
						if (e.total == total) {
							return "Nothing changed since backup " + e.id + " - skipped.";
						}
						break;  // only the newest counts
					}
				}
			}
			std::error_code ec;
			auto dir = a_base / a_folder;
			for (int n = 2; std::filesystem::exists(dir, ec); ++n) {
				dir = a_base / std::format("{}_{}", a_folder, n);
			}
			std::filesystem::create_directories(dir, ec);
			if (ec) {
				Log::Issue(Log::Code::E003_WriteFailed, "backup folder " + dir.string() + ": " + ec.message());
				return "Backup failed: cannot create " + dir.string();
			}
			int written = 0;
			for (std::size_t i = 0; i < sigs.size(); ++i) {
				const auto target = dir / std::filesystem::path(sigs[i].rel);
				std::filesystem::create_directories(target.parent_path(), ec);
				std::string err;
				if (Util::WriteTextAtomic(target, contents[i], err)) {
					++written;
				} else {
					Log::Issue(Log::Code::E003_WriteFailed, "backup: " + err);
				}
			}
			std::string err;
			if (!Util::WriteTextAtomic(dir / kManifest, ManifestText(a_kind, a_reason, NowText(false), sigs), err)) {
				Log::Issue(Log::Code::E003_WriteFailed, "backup manifest: " + err);
				return "Backup failed: " + err;
			}
			Log::Info(std::format("Backup: {} file(s) -> {} ({})", written, dir.string(), a_reason));
			return std::format("Backup {} made: {} file(s) ({}).", dir.filename().string(), written, a_reason);
		}

		void DeleteSnapshot(const Entry& a_entry)
		{
			Entry e;
			std::vector<FileSig> files;
			if (!ReadManifest(a_entry.dir, e, files)) {
				return;  // not ours: never touched
			}
			std::error_code ec;
			for (auto& f : files) {
				if (SafeRel(f.rel)) {
					std::filesystem::remove(a_entry.dir / std::filesystem::path(f.rel), ec);
				}
			}
			std::filesystem::remove(a_entry.dir / kManifest, ec);
			// empty folders only, deepest first
			std::vector<std::filesystem::path> dirs;
			for (std::filesystem::recursive_directory_iterator it(a_entry.dir, ec), end; !ec && it != end; it.increment(ec)) {
				if (it->is_directory()) {
					dirs.push_back(it->path());
				}
			}
			std::sort(dirs.begin(), dirs.end(), [](auto& a, auto& b) { return a.native().size() > b.native().size(); });
			for (auto& d : dirs) {
				if (std::filesystem::is_empty(d, ec)) {
					std::filesystem::remove(d, ec);
				}
			}
			if (std::filesystem::is_empty(a_entry.dir, ec)) {
				std::filesystem::remove(a_entry.dir, ec);
			}
		}

		void Prune()
		{
			const int keep = Get().keep;
			auto list = ListIn(BackupDir());
			int seen = 0;
			for (auto& e : list) {
				if (e.kind != "backup") {
					continue;
				}
				if (++seen > keep) {
					DeleteSnapshot(e);
				}
			}
		}

		void RunInBackground(const std::string& a_reason, bool a_notify)
		{
			if (g_running.exchange(true)) {
				SetLast("A backup is already running - try again in a moment.");
				return;
			}
			const auto base = BackupDir();
			const bool gen = Get().includeGenerated;
			std::thread([base, gen, a_reason, a_notify]() {
				try {
					auto msg = MakeSnapshot(base, NowText(true), "backup", a_reason, gen, true);
					Prune();
					SetLast(msg);
					if (a_notify) {
						Notify::SendGlobal(Notify::Type::Backup, "NBCPP: " + msg);
					}
				} catch (const std::exception& e) {
					SetLast(std::string("Backup failed: ") + e.what());
				} catch (...) {
					SetLast("Backup failed.");
				}
				g_running = false;
			}).detach();
		}

		void SaveNow()
		{
			std::string text;
			{
				std::lock_guard l(g_lock);
				const auto& s = g_cfg;
				text = std::format("; {} - NBCPP backups (menu: Backups). Survives updates.\n[Backup]\nEnabled = {}\nOnDistribute = {}\nOnBake = {}\nOnSettings = {}\nKeep = {}\nIncludeGenerated = {}\nArchiveExports = {}\n",
					kUserMarker, Bool(s.enabled), Bool(s.onDistribute), Bool(s.onBake), Bool(s.onSettings), s.keep, Bool(s.includeGenerated), Bool(s.archiveExports));
			}
			std::string err;
			if (!Util::IsOursOrMissing(kBackupIni, kUserMarker)) {
				Log::Issue(Log::Code::E002_FileNotOwned, "NBCPP/Backup.ini has no NBCPP marker - not overwritten");
			} else if (!Util::WriteTextAtomic(kBackupIni, text, err)) {
				Log::Issue(Log::Code::E003_WriteFailed, "Backup.ini: " + err);
			}
		}
	}

	// ====================================================================== pure

	bool SafeRel(const std::string& a_rel)
	{
		if (a_rel.empty() || a_rel.find("..") != std::string::npos || a_rel.find(':') != std::string::npos || a_rel[0] == '/' || a_rel[0] == '\\') {
			return false;
		}
		return Util::IStartsWith(a_rel, "SKSE/Plugins/");
	}

	std::string TotalHash(std::vector<FileSig> a_files)
	{
		std::sort(a_files.begin(), a_files.end(), [](auto& a, auto& b) { return Util::Lower(a.rel) < Util::Lower(b.rel); });
		std::string s;
		for (auto& f : a_files) {
			s += Util::Lower(f.rel) + "|" + f.hash + "\n";
		}
		return Hex(Util::Fnv1a(s));
	}

	std::string ManifestText(const std::string& a_kind, const std::string& a_reason, const std::string& a_time, const std::vector<FileSig>& a_files)
	{
		std::ostringstream o;
		o << "# " << kMarker << " - NBCPP backup manifest (do not edit; NBCPP only deletes the files listed here)\n";
		o << "Kind = " << a_kind << "\nReason = " << a_reason << "\nTime = " << a_time << "\nVersion = " << kVersion << "\nTotal = " << TotalHash(a_files) << "\n";
		for (auto& f : a_files) {
			o << "File = " << f.rel << "|" << f.hash << "|" << f.size << "|" << f.cat << "\n";
		}
		return o.str();
	}

	bool ParseManifest(const std::string& a_text, Entry& a_entry, std::vector<FileSig>& a_files)
	{
		std::istringstream in(a_text);
		std::string line;
		if (!std::getline(in, line) || line.find(kMarker) == std::string::npos) {
			return false;
		}
		while (std::getline(in, line)) {
			if (!line.empty() && line.back() == '\r') {
				line.pop_back();
			}
			const auto eq = line.find('=');
			if (eq == std::string::npos) {
				continue;
			}
			const auto k = Util::Trim(line.substr(0, eq));
			const auto v = Util::Trim(line.substr(eq + 1));
			if (k == "Kind") a_entry.kind = v;
			else if (k == "Reason") a_entry.reason = v;
			else if (k == "Time") a_entry.time = v;
			else if (k == "Version") a_entry.version = v;
			else if (k == "Total") a_entry.total = v;
			else if (k == "File") {
				auto parts = Util::SplitList(v, '|');
				if (parts.size() >= 4 && SafeRel(Util::Trim(parts[0]))) {
					FileSig f;
					f.rel = Util::Trim(parts[0]);
					f.hash = Util::Trim(parts[1]);
					float sz{};
					f.size = Util::ParseFloat(Util::Trim(parts[2]), sz) && sz >= 0 ? static_cast<std::uintmax_t>(sz) : 0;
					f.cat = Util::Trim(parts[3]).empty() ? 's' : Util::Trim(parts[3])[0];
					a_files.push_back(f);
				}
			}
		}
		a_entry.files = static_cast<int>(a_files.size());
		return !a_entry.kind.empty();
	}

	// ====================================================================== public

	Settings Get()
	{
		std::lock_guard l(g_lock);
		return g_cfg;
	}

	void Set(const Settings& a_settings)
	{
		{
			std::lock_guard l(g_lock);
			g_cfg = a_settings;
			g_cfg.keep = std::clamp(g_cfg.keep, 1, 500);
		}
		Scheduler::Schedule("backup:save", 1.0f, []() { SaveNow(); });
	}

	void Init()
	{
		NBCPP_TRY_BEGIN
		bool opened = false;
		auto entries = Util::ParseIni(kBackupIni, &opened);
		Settings s;
		for (auto& e : entries) {
			if (!Util::IEquals(e.section, "Backup")) {
				continue;
			}
			if (Util::IEquals(e.key, "Enabled")) s.enabled = Util::ParseBool(e.value, true);
			else if (Util::IEquals(e.key, "OnDistribute")) s.onDistribute = Util::ParseBool(e.value, true);
			else if (Util::IEquals(e.key, "OnBake")) s.onBake = Util::ParseBool(e.value, true);
			else if (Util::IEquals(e.key, "OnSettings")) s.onSettings = Util::ParseBool(e.value, true);
			else if (Util::IEquals(e.key, "Keep")) {
				float k{};
				s.keep = Util::ParseFloat(Util::Trim(e.value), k) ? std::clamp(static_cast<int>(k), 1, 500) : 20;
			} else if (Util::IEquals(e.key, "IncludeGenerated")) s.includeGenerated = Util::ParseBool(e.value, true);
			else if (Util::IEquals(e.key, "ArchiveExports")) s.archiveExports = Util::ParseBool(e.value, true);
		}
		{
			std::lock_guard l(g_lock);
			g_cfg = s;
		}
		NBCPP_TRY_END("Backup::Init")
	}

	bool UsesOutputFolder()
	{
		return !OutputBase().empty();
	}

	std::filesystem::path BackupDir()
	{
		auto out = OutputBase();
		return out.empty() ? kFallbackDir : out / "NBCPP_Backups";
	}

	std::filesystem::path ProfileDir()
	{
		auto out = OutputBase();
		return out.empty() ? kFallbackProfiles : out / "NBCPP_Profiles";
	}

	void Request(Trigger a_trigger, const std::string& a_reason)
	{
		const auto s = Get();
		if (!s.enabled) {
			return;
		}
		if ((a_trigger == Trigger::Distribute && !s.onDistribute) || (a_trigger == Trigger::Bake && !s.onBake) || (a_trigger == Trigger::Settings && !s.onSettings)) {
			return;
		}
		// settings saves come in bursts: one backup when it is quiet for a while
		const float delay = a_trigger == Trigger::Settings ? 30.0f : 5.0f;
		Scheduler::Schedule("backup:auto", delay, [a_reason]() { RunInBackground("auto: " + a_reason, true); });
	}

	std::string BackupNow(const std::string& a_reason)
	{
		RunInBackground(a_reason, false);
		return "Backup running... (result below in a moment)";
	}

	std::string LastResult()
	{
		std::lock_guard l(g_lock);
		return g_last;
	}

	std::vector<Entry> List()
	{
		return ListIn(BackupDir());
	}

	std::vector<Entry> Profiles()
	{
		return ListIn(ProfileDir());
	}

	Plan PlanRestore(const Entry& a_entry)
	{
		Plan p;
		Entry e;
		std::vector<FileSig> files;
		if (!ReadManifest(a_entry.dir, e, files)) {
			p.error = "Not an NBCPP backup (manifest missing or changed).";
			return p;
		}
		std::set<std::string> inBackup;
		for (auto& f : files) {
			if (f.cat != 's') {
				continue;  // generated files are rebuilt from the restored settings
			}
			inBackup.insert(Util::Lower(f.rel));
			const auto disk = DiskOf(f.rel);
			std::string cur;
			std::error_code ec;
			if (!std::filesystem::exists(disk, ec)) {
				p.added.push_back(f.rel);
			} else if (!HasMarker(disk) && !IsKnownJson(f.rel)) {
				p.blocked.push_back(f.rel);  // a file without NBCPP's marker is never overwritten
			} else if (Util::ReadText(disk, cur) && Hex(Util::Fnv1a(cur)) == f.hash) {
				p.same.push_back(f.rel);
			} else {
				p.changed.push_back(f.rel);
			}
		}
		for (auto& [disk, cat] : Collect(false)) {
			const auto rel = RelOf(disk);
			if (!inBackup.count(Util::Lower(rel))) {
				p.kept.push_back(rel);  // newer than the backup: kept (a restore never deletes)
			}
		}
		return p;
	}

	std::string Restore(const Entry& a_entry)
	{
		std::string msg;
		NBCPP_TRY_BEGIN
		auto plan = PlanRestore(a_entry);
		if (!plan.error.empty()) {
			return plan.error;
		}
		Entry e;
		std::vector<FileSig> files;
		ReadManifest(a_entry.dir, e, files);
		// safety copy of the current state first (never skipped)
		const auto safety = MakeSnapshot(BackupDir(), NowText(true), "backup", "before restore of " + a_entry.id, Get().includeGenerated, false);
		std::set<std::string> todo;
		for (auto& r : plan.added) {
			todo.insert(Util::Lower(r));
		}
		for (auto& r : plan.changed) {
			todo.insert(Util::Lower(r));
		}
		int written = 0, failed = 0;
		for (auto& f : files) {
			if (f.cat != 's' || !todo.count(Util::Lower(f.rel))) {
				continue;
			}
			std::string text;
			if (!Util::ReadText(a_entry.dir / std::filesystem::path(f.rel), text) || Hex(Util::Fnv1a(text)) != f.hash) {
				++failed;  // damaged backup file: leave the current one
				continue;
			}
			const auto disk = DiskOf(f.rel);
			std::error_code ec;
			std::filesystem::create_directories(disk.parent_path(), ec);
			std::string err;
			if (Util::WriteTextAtomic(disk, text, err)) {
				++written;
			} else {
				++failed;
				Log::Issue(Log::Code::E003_WriteFailed, "restore: " + err);
			}
		}
		// load everything again
		Store::Get().LoadAll();
		Shape::ReloadSettings();
		Distribute::Init();
		Notify::Init();
		Perf::Init();
		Reset::ReloadSettings();
		Init();
		Apply::Request(0.2f);
		msg = std::format("Restored {} from {}: {} file(s) written, {} unchanged, {} kept (newer), {} failed/blocked. Safety backup: {} "
						  "GT & Scenes settings are read at the next game start.",
			a_entry.kind, a_entry.id, written, plan.same.size(), plan.kept.size(), failed + static_cast<int>(plan.blocked.size()), safety);
		Log::Info(msg);
		Notify::SendGlobal(Notify::Type::Backup, "NBCPP: restored " + a_entry.id);
		NBCPP_TRY_END("Backup::Restore")
		if (msg.empty()) {
			msg = "Restore failed - see NBCPP.log";
		}
		SetLast(msg);
		return msg;
	}

	std::string ExportProfile(const std::string& a_name)
	{
		auto name = Util::SafeName(Util::Trim(a_name));
		if (name.empty()) {
			return "Give the profile a name.";
		}
		auto msg = MakeSnapshot(ProfileDir(), name, "profile", "profile " + a_name, false, false);
		SetLast(msg);
		return msg;
	}

	std::string DeleteProfile(const Entry& a_entry)
	{
		DeleteSnapshot(a_entry);
		return "Profile " + a_entry.id + " deleted.";
	}

	void ArchiveExport(const std::filesystem::path& a_file, const std::string& a_sub)
	{
		NBCPP_TRY_BEGIN
		if (!Get().archiveExports) {
			return;
		}
		auto out = OutputBase();
		if (out.empty()) {
			return;
		}
		std::string text;
		if (!Util::ReadText(a_file, text)) {
			return;
		}
		const auto dir = out / "NBCPP_Exports" / Util::SafeName(a_sub);
		std::error_code ec;
		std::filesystem::create_directories(dir, ec);
		const auto target = dir / a_file.filename();
		if (std::filesystem::exists(target, ec) && !HasMarker(target)) {
			// an archive copy must carry NBCPP's marker to be replaced; keep both
			return;
		}
		std::string err;
		if (!HasMarker(a_file)) {
			return;  // only NBCPP-marked files go into the output folder (its safety check relies on that)
		}
		if (!Util::WriteTextAtomic(target, text, err)) {
			Log::Issue(Log::Code::E003_WriteFailed, "archive: " + err);
		}
		NBCPP_TRY_END("Backup::ArchiveExport")
	}

	std::string Status()
	{
		const auto s = Get();
		if (!s.enabled) {
			return "Backups: off";
		}
		return std::format("Backups: on, keep {}, in {}", s.keep, UsesOutputFolder() ? "the output folder" : "NBCPP\\Backups (no output folder set)");
	}
}
