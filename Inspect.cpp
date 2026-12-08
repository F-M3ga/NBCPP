#include "Distribute.h"
#include "Engines.h"
#include "Perf.h"
#include "Inspect.h"
#include "Integrations.h"
#include "Shape.h"
#include "CBPCApi.h"
#include "CbpcData.h"
#include "Config.h"
#include "Data.h"
#include "Game.h"
#include "Log.h"
#include "Papyrus.h"
#include "SMP.h"
#include "Util.h"

namespace NBCPP::Inspect
{
	namespace
	{
		std::mutex g_lock;
		Report g_report;
		Report g_side;  // quiet report for the Assign NPC Preset Directly tab "Current:" labels (does not disturb the Troubleshoot: Inspect Body Physics tab)
		struct EngineEntry
		{
			std::map<std::string, std::string> engines;
			std::chrono::steady_clock::time_point when;
		};
		std::map<std::string, EngineEntry> g_engines;  // key -> region -> "CBPC" / "SMP" / "CBPC + SMP" / "none"
		std::string g_enginesPending;

		// g_lock held
		void StoreEngines(const Report& a_rep)
		{
			if (a_rep.key.empty() || !a_rep.ready || a_rep.smpPending) {
				return;
			}
			EngineEntry e;
			e.when = std::chrono::steady_clock::now();
			for (auto& reg : a_rep.regions) {
				bool cbpc = false;
				for (auto& a : reg.aliases) {
					cbpc = cbpc || !a.nodes.empty();
				}
				const bool smp = !reg.smpBones.empty();
				e.engines[reg.name] = cbpc && smp ? "CBPC + SMP" : cbpc ? "CBPC" : smp ? "SMP" : "none";
			}
			if (g_engines.size() > 50) {
				g_engines.clear();
			}
			g_engines[a_rep.key] = std::move(e);
			if (g_enginesPending == a_rep.key) {
				g_enginesPending.clear();
			}
		}
		std::uint64_t g_generation{ 0 };
		std::string g_testStatus;

		void SetTestStatus(const std::string& s)
		{
			std::lock_guard l(g_lock);
			g_testStatus = s;
		}

		// <bone name="X"> entries of an SMP xml (only what we need, no full parser)
		std::vector<std::string> BonesInXml(const std::filesystem::path& a_path)
		{
			std::vector<std::string> out;
			std::string text;
			if (!Util::ReadText(a_path, text)) {
				return out;
			}
			std::size_t pos = 0;
			while ((pos = text.find("<bone", pos)) != std::string::npos) {
				auto end = text.find('>', pos);
				if (end == std::string::npos) {
					break;
				}
				const auto tag = text.substr(pos, end - pos);
				pos = end;
				if (tag.size() > 5 && !std::isspace(static_cast<unsigned char>(tag[5]))) {
					continue;  // <bone-default> etc.
				}
				auto n = tag.find("name=\"");
				if (n == std::string::npos) {
					continue;
				}
				n += 6;
				auto q = tag.find('"', n);
				if (q != std::string::npos && std::find(out.begin(), out.end(), tag.substr(n, q - n)) == out.end()) {
					out.push_back(tag.substr(n, q - n));
				}
			}
			return out;
		}

		std::vector<Cbpc::BounceFile> OurBounceFiles()
		{
			std::vector<Cbpc::BounceFile> out;
			std::error_code ec;
			for (std::filesystem::directory_iterator it(kPluginDir, ec), end; !ec && it != end; it.increment(ec)) {
				auto lower = Util::Lower(it->path().filename().string());
				if (!lower.starts_with("cbpconfig_nbcpp_") || !lower.ends_with(".txt")) {
					continue;
				}
				std::string text;
				if (Util::ReadText(it->path(), text)) {
					out.push_back(Cbpc::ParseBounceConfig(text, it->path().filename().string()));
				}
			}
			return out;
		}

		void FillSmp(std::uint64_t a_generation, const std::vector<SMP::PhysicsFile>& a_files, bool a_side)
		{
			const auto& cfg = Config();
			std::map<std::string, std::vector<std::string>> bonesByRegion;
			std::map<std::string, std::set<std::string>> filesByRegion;
			std::vector<std::string> lines;
			for (auto& f : a_files) {
				lines.push_back(std::format("{}: {}{}", f.armorAddon, f.file, f.ours ? " (NBCPP copy of " + f.original + ")" : ""));
				for (auto& bone : BonesInXml(SMP::DiskPathFor(f.file))) {
					if (auto r = cfg.RegionForBone(bone)) {
						auto& v = bonesByRegion[r->name];
						if (std::find(v.begin(), v.end(), bone) == v.end()) {
							v.push_back(bone);
						}
						filesByRegion[r->name].insert(f.original);
					}
				}
			}
			std::lock_guard l(g_lock);
			auto& target = a_side ? g_side : g_report;
			if (target.generation != a_generation) {
				return;  // a newer report was requested
			}
			target.smpFiles = lines;
			target.smpPending = false;
			for (auto& reg : target.regions) {
				reg.smpBones = bonesByRegion[reg.name];
				reg.smpFiles.assign(filesByRegion[reg.name].begin(), filesByRegion[reg.name].end());
				bool cbpc = false;
				for (auto& a : reg.aliases) {
					cbpc = cbpc || !a.nodes.empty();
				}
				if (cbpc && !reg.smpBones.empty()) {
					reg.notes.push_back("CBPC and SMP both move this region. If it twitches, they fight: remove one (CBPC master config line or the SMP xml).");
				}
				if (!cbpc && reg.smpBones.empty() && reg.collisionNodes.empty()) {
					reg.notes.push_back("Nothing moves this region (no CBPC alias with nodes, no SMP bones).");
				}
			}
			StoreEngines(target);
		}

		void Build(const std::string& a_key, bool a_side)
		{
			Report rep;
			auto actor = Game::FindActor(a_key);
			{
				std::lock_guard l(g_lock);
				rep.generation = ++g_generation;
			}
			rep.key = a_key;
			if (!actor) {
				rep.ready = true;
				rep.notes.push_back("NPC not found (not loaded?).");
				std::lock_guard l(g_lock);
				(a_side ? g_side : g_report) = rep;
				if (a_side && g_enginesPending == a_key) {
					g_enginesPending.clear();
				}
				return;
			}
			rep.name = Game::NameFor(actor);
			const auto& cfg = Config();
			auto& data = CbpcData::Get();
			auto& store = Store::Get();
			std::unique_lock g(store.lock);

			std::map<std::string, std::string> sources;
			auto eff = cfg.enabled ? EffectivePresets(actor, &sources) : std::map<std::string, std::string>{};
			if (cfg.enabled) {
				// Quick distribute decides some regions (in NBCPP's order)
				for (auto& [region, e] : Distribute::EffectiveFor(actor)) {
					eff[region] = e.preset;
					sources[region] = e.source;
				}
			}
			if (!cfg.enabled) {
				rep.notes.push_back("NBCPP is OFF - you see your normal setup.");
			}

			// bounce: non-conditional files in name order, then matching conditional files the way CBPC merges them
			std::vector<const Cbpc::BounceFile*> plain, cond;
			auto ours = OurBounceFiles();
			for (auto& b : data.bounce) {
				(b.conditional ? cond : plain).push_back(&b);
			}
			for (auto& b : ours) {
				if (b.conditional) {
					cond.push_back(&b);
				}
			}
			std::vector<const Cbpc::BounceFile*> matching;
			for (auto* b : cond) {
				std::string unknown;
				auto t = Evaluate(b->cond, actor, &unknown);
				if (t == Tri::True) {
					matching.push_back(b);
				} else if (t == Tri::Unknown && !unknown.empty()) {
					rep.notes.push_back(std::format("{}: condition '{}' cannot be checked by NBCPP - shown as not matching", b->file, unknown));
				}
			}
			// CBPC: sorted priority desc, AND count desc, file name desc - merged from the back (highest last)
			std::sort(matching.begin(), matching.end(), [](const Cbpc::BounceFile* a, const Cbpc::BounceFile* b) {
				if (a->priority != b->priority) {
					return a->priority > b->priority;
				}
				if (a->cond.AndCount() != b->cond.AndCount()) {
					return a->cond.AndCount() > b->cond.AndCount();
				}
				return Util::Lower(a->file) > Util::Lower(b->file);
			});
			std::vector<const Cbpc::BounceFile*> order = plain;
			for (auto it = matching.rbegin(); it != matching.rend(); ++it) {
				order.push_back(*it);
			}

			for (auto& region : cfg.regions) {
				RegionInfo ri;
				ri.name = region.name;
				if (auto it = eff.find(region.name); it != eff.end()) {
					ri.preset = it->second;
					ri.presetFrom = sources[region.name];
				}
				for (auto& alias : data.AliasesForRegion(region.name)) {
					AliasInfo ai;
					ai.alias = alias;
					for (auto& m : data.map) {
						if (m.alias != alias) {
							continue;
						}
						auto t = m.cond.Empty() ? Tri::True : Evaluate(m.cond, actor);
						if (t == Tri::True && std::find(ai.nodes.begin(), ai.nodes.end(), m.node) == ai.nodes.end()) {
							ai.nodes.push_back(m.node);
						}
					}
					for (auto* b : order) {
						auto it = b->values.find(alias);
						if (it == b->values.end()) {
							continue;
						}
						ai.files.push_back(b->file);
						for (auto& [param, v] : it->second) {
							ai.values[param] = { v, b->file };
						}
					}
					if (!ai.nodes.empty() || !ai.values.empty()) {
						ri.aliases.push_back(std::move(ai));
					}
				}
				ri.collisionNodes = data.CollisionNodesForRegion(region.name);
				if (Env::PPALoaded() && (Util::IContains(region.name, "genital") || Util::IContains(region.name, "vagina"))) {
					ri.notes.push_back("PPA (Procedural Penis Animations) is loaded: during sex scenes PPA moves the penis and opens vagina / anus itself - CBPC / SMP tuning shows mainly outside scenes.");
				}
				if (Env::SPSLoaded() && Util::IContains(region.name, "genital")) {
					ri.notes.push_back("Schlong Physics Swapper is loaded: it swaps the genital SMP files and CBPC map itself (by default only for the player and its managed NPC list).");
				}
				rep.regions.push_back(std::move(ri));
			}
			if (auto c = CollisionSourceFor(actor)) {
				rep.collisionFile = c->file;
			}
			if (!Config().collisionEnabled) {
				rep.notes.push_back("Collision presets are off in settings.");
			}
			// Quick distribute / performance
			if (cfg.enabled) {
				for (auto& [region, e] : Distribute::EffectiveFor(actor)) {
					if (e.source.starts_with("Quick distribute")) {
						rep.notes.push_back(std::format("{}: {} ({})", region, e.preset, e.source));
					}
				}
				if (Distribute::PendingChanges()) {
					rep.notes.push_back("Quick distribute was edited but not distributed yet - the game still uses the last distributed set.");
				}
			}
			if (Futa::IsFuta(a_key)) {
				rep.notes.push_back("Futa (female with schlong bones): Schlong (Genitals) presets apply; rules / groups can filter futa.");
			}
			for (auto& [region, mode] : Engine::For(a_key)) {
				rep.notes.push_back(std::format("{}: engine set to '{}' for this character (Assign NPC Preset Directly tab).", RegionLabel(region), Engine::ModeName(mode)));
			}
			if (Perf::IsCulled(actor->GetFormID())) {
				rep.notes.push_back("Performance: this character is far away - its physics are switched off (culling) until you come closer.");
			} else if (!Perf::SmpAllowedFor(actor)) {
				rep.notes.push_back("Performance: NBCPP's SMP presets are not given to this character (SMP only for you + followers, or outside the SMP radius).");
			}
			// shape mode / GT / scenes
			if (auto si = Shape::InfoFor(actor->GetFormID())) {
				std::string line = "Shape: " + si->source + (si->body.empty() ? "" : " (" + si->body + ")");
				for (int z = 0; z < Shape::kZones; ++z) {
					const auto zi = static_cast<std::size_t>(z);
					if (si->size[zi] >= 0.0f) {
						line += std::format(" | {} {:.1f}{}{}", Shape::ZoneName(z), si->size[zi], si->step[zi] >= 0 ? std::format(" step {}", si->step[zi]) : "", si->yielded[zi] ? " (Shape Physics mod)" : "");
					}
				}
				rep.notes.push_back(line);
				if (!si->note.empty()) {
					rep.notes.push_back("Shape problem: " + si->note);
				}
				if (auto c = Shape::CollisionAdaptFor(actor->GetFormID()); c && !c->reference.empty()) {
					rep.notes.push_back(std::format("Adaptive collision: {} bone(s) fitted against {}{}", c->nodes.size(), c->reference,
						!Shape::AdaptiveCollisionActive() ? " (inactive)" : c->signature.empty() ? " - same as reference, unchanged" : " - spheres adapted"));
				}
			} else if (Shape::Get().enabled) {
				rep.notes.push_back("Shape: not measured yet (out of range, or measuring).");
			}
			if (GT::IsGTBody(actor)) {
				std::string src;
				const auto preset = GT::PresetFor(actor, &src);
				rep.notes.push_back(std::format("GT Softbody body{}{}", GT::IsUltraBody(actor) ? " (Ultra)" : "", preset.empty() ? "" : " - NBCPP GT preset " + preset + " (" + src + ")"));
			}
			for (auto& a : Scenes::ActiveActors()) {
				if (a.id == actor->GetFormID()) {
					rep.notes.push_back(std::format("In an OStim scene:{}{}{}", a.cbpcScene ? " scene presets" : "", a.toggledSmp ? " switched to SMP" : "", a.ultra ? " Ultra" : ""));
				}
			}
			rep.ready = true;
			rep.smpPending = Env::FSMPLoaded();
			const auto gen = rep.generation;
			{
				std::lock_guard l(g_lock);
				(a_side ? g_side : g_report) = rep;
				StoreEngines(rep);  // without FSMP the report is complete now
			}
			g.unlock();  // never hold the store lock while calling into Papyrus
			if (Env::FSMPLoaded()) {
				SMP::QueryPhysicsFiles(actor, [gen, a_side](std::vector<SMP::PhysicsFile> files) {
					FillSmp(gen, files, a_side);
				});
			}
		}
	}

	void Request(const std::string& a_key)
	{
		{
			std::lock_guard l(g_lock);
			g_report = {};
		}
		if (auto task = SKSE::GetTaskInterface()) {
			task->AddTask([a_key]() {
				NBCPP_TRY_BEGIN
				Build(a_key, false);
				NBCPP_TRY_END("Inspect")
			});
		}
	}

	std::optional<std::map<std::string, std::string>> EnginesFor(const std::string& a_key, float a_maxAgeSeconds)
	{
		if (a_key.empty()) {
			return std::nullopt;
		}
		std::optional<std::map<std::string, std::string>> out;
		bool request = false;
		{
			std::lock_guard l(g_lock);
			auto it = g_engines.find(a_key);
			const bool fresh = it != g_engines.end() && std::chrono::steady_clock::now() - it->second.when < std::chrono::milliseconds(static_cast<int>(a_maxAgeSeconds * 1000.0f));
			if (it != g_engines.end()) {
				out = it->second.engines;
			}
			if (!fresh && g_enginesPending.empty()) {
				g_enginesPending = a_key;
				request = true;
			}
		}
		if (request) {
			Scheduler::Schedule("inspect:engines", 0.0f, [a_key]() {
				NBCPP_TRY_BEGIN
				Build(a_key, true);
				NBCPP_TRY_END("Inspect engines")
				// safety: never stay "pending" forever (e.g. FSMP never answers)
				Scheduler::Schedule("inspect:enginesreset", 5.0f, []() {
					std::lock_guard l(g_lock);
					g_enginesPending.clear();
				});
			});
		}
		return out;
	}

	Report Get()
	{
		std::lock_guard l(g_lock);
		return g_report;
	}

	std::string ToText(const Report& r)
	{
		std::ostringstream o;
		o << "NBCPP inspect: " << r.name << " (" << r.key << ")\n";
		o << "Collision config used: " << (r.collisionFile.empty() ? "none" : r.collisionFile) << "\n";
		for (auto& n : r.notes) {
			o << "! " << n << "\n";
		}
		for (auto& reg : r.regions) {
			o << "\n[" << reg.name << "] preset: " << (reg.preset.empty() ? "-" : reg.preset + " (" + reg.presetFrom + ")") << "\n";
			for (auto& a : reg.aliases) {
				o << "  CBPC " << a.alias << " nodes: ";
				for (auto& n : a.nodes) {
					o << n << "; ";
				}
				o << "\n    files: ";
				for (auto& f : a.files) {
					o << f << " > ";
				}
				o << "\n";
				for (auto& [p, s] : a.values) {
					o << "    " << p << " = " << Util::FormatFloat(s.value.w100) << " " << Util::FormatFloat(s.value.w0) << "  (" << s.file << ")\n";
				}
			}
			if (!reg.smpBones.empty()) {
				o << "  SMP bones: ";
				for (auto& b : reg.smpBones) {
					o << b << "; ";
				}
				o << "\n";
			}
			if (!reg.collisionNodes.empty()) {
				o << "  collision nodes: ";
				for (auto& b : reg.collisionNodes) {
					o << b << "; ";
				}
				o << "\n";
			}
			for (auto& n : reg.notes) {
				o << "  ! " << n << "\n";
			}
		}
		o << "\nSMP files:\n";
		for (auto& f : r.smpFiles) {
			o << "  " << f << "\n";
		}
		return o.str();
	}

	bool Save(const Report& a_report, std::string& a_msg)
	{
		auto name = Util::SafeName(a_report.name.empty() ? a_report.key : a_report.name);
		auto path = kExportDir / ("Inspect_" + (name.empty() ? std::string("npc") : name) + ".txt");
		std::string err;
		if (!Util::WriteTextAtomic(path, "# " + std::string(kMarker) + " - inspect report\n" + ToText(a_report), err)) {
			a_msg = err;
			return false;
		}
		a_msg = "Saved " + path.string();
		return true;
	}

	void TestRegion(const std::string& a_key, const std::string& a_region, int a_what, float a_seconds)
	{
		auto task = SKSE::GetTaskInterface();
		if (!task) {
			return;
		}
		task->AddTask([a_key, a_region, a_what, a_seconds]() {
			NBCPP_TRY_BEGIN
			auto actor = Game::FindActor(a_key);
			if (!actor || !actor->Is3DLoaded()) {
				SetTestStatus("NPC not loaded.");
				return;
			}
			const auto actorId = actor->GetFormID();
			std::string status;
			if (a_what == 0 || a_what == 2) {
				auto cbpc = CBPC::GetInterface();
				std::vector<std::string> nodes;
				for (auto& alias : CbpcData::Get().AliasesForRegion(a_region)) {
					for (auto& n : CbpcData::Get().NodesForAlias(alias)) {
						nodes.push_back(n);
					}
				}
				if (!cbpc) {
					status += "CBPC not found. ";
				} else if (nodes.empty()) {
					status += "CBPC: no nodes in this region. ";
				} else {
					for (auto& n : nodes) {
						cbpc->StopPhysics(actor, n.c_str());
					}
					status += std::format("CBPC off on {} node(s). ", nodes.size());
					Scheduler::Schedule(std::format("test-cbpc:{:08X}:{}", actorId, a_region), a_seconds, [actorId, nodes]() {
						auto a = RE::TESForm::LookupByID<RE::Actor>(actorId);
						auto c = CBPC::GetInterface();
						if (a && c) {
							for (auto& n : nodes) {
								c->StartPhysics(a, n.c_str());
							}
						}
						SetTestStatus("Test finished - physics back on.");
					});
				}
			}
			if ((a_what == 1 || a_what == 2) && Env::FSMPLoaded()) {
				status += "SMP: switching off... ";
				SMP::QueryPhysicsFiles(actor, [actorId, a_region, a_seconds](std::vector<SMP::PhysicsFile> files) {
					std::vector<std::string> bones;
					for (auto& f : files) {
						for (auto& b : BonesInXml(SMP::DiskPathFor(f.file))) {
							auto r = Config().RegionForBone(b);
							if (r && Util::IEquals(r->name, a_region) && std::find(bones.begin(), bones.end(), b) == bones.end()) {
								bones.push_back(b);
							}
						}
					}
					if (bones.empty()) {
						SetTestStatus("SMP: no bones of this region on this NPC.");
						return;
					}
					// back on the main thread for the Papyrus call
					SKSE::GetTaskInterface()->AddTask([actorId, a_region, bones, a_seconds]() {
						auto a = RE::TESForm::LookupByID<RE::Actor>(actorId);
						if (!a) {
							return;
						}
						SMP::TogglePhysics(a, bones, false, [actorId, a_region, bones, a_seconds](std::vector<bool> prev) {
							SetTestStatus(std::format("SMP off on {} bone(s) for {:.0f} s.", bones.size(), a_seconds));
							std::vector<std::string> restore;
							for (std::size_t i = 0; i < bones.size(); ++i) {
								if (i >= prev.size() || prev[i]) {
									restore.push_back(bones[i]);
								}
							}
							Scheduler::Schedule(std::format("test-smp:{:08X}:{}", actorId, a_region), a_seconds, [actorId, restore]() {
								if (auto a2 = RE::TESForm::LookupByID<RE::Actor>(actorId)) {
									SMP::TogglePhysics(a2, restore, true, [](std::vector<bool>) { SetTestStatus("Test finished - physics back on."); });
								}
							});
						});
					});
				});
			} else if (a_what == 1) {
				status += "SMP (FSMP) not loaded. ";
			}
			SetTestStatus(status + std::format("Watch the NPC for {:.0f} s: what still moves is not driven by what you switched off.", a_seconds));
			NBCPP_TRY_END("Inspect::TestRegion")
		});
	}

	std::string TestStatus()
	{
		std::lock_guard l(g_lock);
		return g_testStatus;
	}
}
