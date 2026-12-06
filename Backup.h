#pragma once

// Backups / archive (Simple): snapshots of NBCPP's own settings + generated files, so you can always go back.
// Where: <output folder>\NBCPP_Backups\<date_time>\  (the empty "NBCPP Output" mod), or NBCPP\Backups when no
// output folder is set. Files that must live in MO2's Overwrite stay there - the backup is a copy.
// Safety: a backup only reads; a restore only writes NBCPP's own settings files (never another mod's file) and
// makes a "before restore" backup first. Identical backups are skipped. Old backups beyond "Keep" are removed
// (only files listed in that backup's own manifest).

namespace NBCPP::Backup
{
	struct Settings
	{
		bool enabled{ true };
		bool onDistribute{ true };   // automatic backup after Quick distribute
		bool onBake{ true };         // ... after an SMP Lab bake
		bool onSettings{ true };     // ... after settings / rules / presets / NPC assignments were saved (bundled)
		int keep{ 20 };              // newest N automatic + manual backups are kept
		bool includeGenerated{ true };  // also archive the generated CBPC files (they are rebuilt on restore anyway)
		bool archiveExports{ true };    // copy exported files into <output folder>\NBCPP_Exports too
	};
	Settings Get();
	void Set(const Settings& a_settings);  // NBCPP/Backup.ini
	void Init();

	std::filesystem::path BackupDir();   // where backups go now
	std::filesystem::path ProfileDir();  // where settings profiles go
	bool UsesOutputFolder();

	// Thread safe. Automatic backup a few seconds later (bundled; skipped when nothing changed).
	enum class Trigger { Distribute, Bake, Settings };
	void Request(Trigger a_trigger, const std::string& a_reason);
	// Main thread or any: makes a backup now (in the background). Message on the result line of the menu.
	std::string BackupNow(const std::string& a_reason);
	std::string LastResult();

	struct Entry
	{
		std::string id;      // folder name
		std::string kind;    // "backup" / "profile"
		std::string reason, time, version;
		int files{ 0 };
		std::string total;   // content hash
		std::filesystem::path dir;
	};
	std::vector<Entry> List();      // newest first
	std::vector<Entry> Profiles();

	struct Plan
	{
		std::vector<std::string> added, changed, same, kept, blocked;  // relative paths
		std::string error;
	};
	Plan PlanRestore(const Entry& a_entry);
	// Main thread: restores settings files, reloads NBCPP's data and applies. A "before restore" backup is made first.
	std::string Restore(const Entry& a_entry);

	std::string ExportProfile(const std::string& a_name);  // settings only
	std::string DeleteProfile(const Entry& a_entry);

	// Copies an exported file into <output folder>\NBCPP_Exports\<a_sub>\ (when archiveExports and an output folder is set).
	void ArchiveExport(const std::filesystem::path& a_file, const std::string& a_sub);

	std::string Status();

	// pure (unit tested)
	struct FileSig
	{
		std::string rel;
		std::string hash;
		std::uintmax_t size{ 0 };
		char cat{ 's' };  // 's' settings, 'g' generated
	};
	std::string TotalHash(std::vector<FileSig> a_files);
	std::string ManifestText(const std::string& a_kind, const std::string& a_reason, const std::string& a_time, const std::vector<FileSig>& a_files);
	bool ParseManifest(const std::string& a_text, Entry& a_entry, std::vector<FileSig>& a_files);
	bool SafeRel(const std::string& a_rel);  // relative, no "..", inside SKSE/Plugins
}
