#include "Apply.h"
#include "Yield.h"
#include "CBPCApi.h"
#include "CbpcData.h"
#include "Config.h"
#include "Data.h"
#include "Distribute.h"
#include "Engines.h"
#include "Game.h"
#include "Integrations.h"
#include "Log.h"
#include "Notify.h"
#include "Papyrus.h"
#include "Perf.h"
#include "Resolve.h"
#include "SMP.h"
#include "Shape.h"
#include "Util.h"

namespace NBCPP::Apply
{
	namespace
	{
		std::atomic<bool> g_heldReload{ false };  // a CBPC reload waits for the end of an OStim scene (complete ignore)
		bool g_bypassHold{ false };                // (main thread) ApplySceneSwitch: reload even during the scene
		std::string g_sceneExclusion;              // (main thread, during ApplyAll) leaves pre-NBCPP scene characters out
		std::mutex g_statusLock;
		std::string g_lastStatus = "Not applied yet";
		std::set<std::string> g_warnedOnce;

		constexpr auto kBouncePrefix = "cbpconfig_nbcpp_"sv;
		constexpr auto kCollisionPrefix = "cbpcollisionconfig_nbcpp_"sv;

		void SetStatus(const std::string& s)
		{
			std::lock_guard l(g_statusLock);
			g_lastStatus = s;
		}

		bool WarnOnce(const std::string& id)
		{
			std::lock_guard l(g_statusLock);
			return g_warnedOnce.insert(id).second;
		}

		bool IsOurFileName(const std::string& a_lowerName)
		{
			return (a_lowerName.starts_with(kBouncePrefix) || a_lowerName.starts_with(kCollisionPrefix)) && a_lowerName.ends_with(".txt");
		}

		// ------------------------------------------------------------------ targets
		// One CBPC file "who" (conditions) + "what" (region -> preset).
		struct Target
		{
			std::string tag;         // used in the file name
			std::string conditions;  // CBPC condition string
			int rank{ 0 };           // higher wins (managed NPCs above all rules)
			std::map<std::string, std::string> presets;  // region -> preset
			std::optional<SimpleParams> tweak;           // per NPC sliders (bounce targets only)
			std::shared_ptr<Shape::CollisionAdapt> adapt;  // adaptive collision (collision targets only)
			std::string describe;    // for the file header
			// Quick distribute: presets = HIGH end, lowPresets = LOW end of each region
			bool blend{ false };
			std::map<std::string, std::string> lowPresets;
			float blendT{ -1.0f };   // < 0: weight blend (CBPC weight 0 = low, 100 = high), else body step 0..1
		};

		std::string OrJoin(const std::vector<std::string>& a_items)
		{
			std::string out;
			for (auto& c : a_items) {
				out += (out.empty() ? "" : " OR ") + c;
			}
			return out;
		}

		bool RuleActive(const Store& a_store, const Rule& a_rule)
		{
			return a_store.RuleOn(a_rule) && !a_rule.presets.empty();
		}

		// Rules ordered like EffectivePresets decides: priority, then position in the list (later wins).
		std::vector<const Rule*> OrderedRules(const Store& a_store)
		{
			std::vector<const Rule*> out;
			for (auto& r : a_store.rules) {
				if (RuleActive(a_store, r)) {
					out.push_back(&r);
				}
			}
			std::stable_sort(out.begin(), out.end(), [](const Rule* a, const Rule* b) { return a->priority < b->priority; });
			return out;
		}

		std::string RuntimeConditions(const Rule& a_rule)
		{
			std::vector<std::string> items;
			for (auto id : RuntimeCache::Members(a_rule.Id())) {
				if (auto actor = RE::TESForm::LookupByID<RE::Actor>(id)) {
					items.push_back(Store::ConditionFor(Game::KeyFor(actor)));
				}
			}
			return OrJoin(items);
		}

		// Managed NPCs grouped by (region, preset) and rules per region -> bounce targets.
		std::vector<Target> BounceTargets(const Store& a_store, int a_rankManaged, const std::vector<const Rule*>& a_rules, int a_ruleOffset)
		{
			std::vector<Target> out;
			// (region, preset, tweak signature) -> conditions; NPCs with their own sliders get their own file
			std::map<std::tuple<std::string, std::string, std::string>, std::pair<std::vector<std::string>, std::optional<SimpleParams>>> groups;
			for (auto& [key, npc] : a_store.npcs) {
				for (auto& [region, preset] : npc.regions) {
					std::optional<SimpleParams> tweak;
					if (auto tw = npc.tweaks.find(region); tw != npc.tweaks.end() && !tw->second.simple.IsNeutral()) {
						tweak = tw->second.simple;
					}
					auto& g = groups[{ region, preset, tweak ? tweak->Signature() : std::string{} }];
					g.first.push_back(Store::ConditionFor(key));
					g.second = tweak;
				}
			}
			for (auto& [id, group] : groups) {
				const auto& [region, preset, sig] = id;
				Target t;
				t.tag = "N_" + Util::SafeName(region) + "_" + Util::SafeName(preset);
				if (!sig.empty()) {
					t.tag += std::format("_T{:08X}", static_cast<std::uint32_t>(Util::Fnv1a(sig) & 0xFFFFFFFF));
				}
				t.conditions = OrJoin(group.first);
				t.rank = a_rankManaged;
				t.presets[region] = preset;
				t.tweak = group.second;
				t.describe = std::format("{} NPC assignment(s), region {}, preset {}{}", group.first.size(), region, preset, sig.empty() ? "" : " + NPC sliders");
				out.push_back(std::move(t));
			}
			if (!Config().rulesEnabled) {
				return out;
			}
			for (std::size_t rank = 0; rank < a_rules.size(); ++rank) {
				const auto& r = *a_rules[rank];
				const auto cond = r.IsRuntime() ? RuntimeConditions(r) : r.NativeConditions();
				if (cond.empty()) {
					continue;  // runtime rule without matching NPCs (yet)
				}
				if (cond == kNeverCondition) {
					if (WarnOnce("never:" + r.Id())) {
						Log::Issue(Log::Code::W112_RuleSkipped, std::format("rule '{}' ({}): a list contains only entries CBPC cannot read (no ( ) [ ] {{ }} # = allowed) - rule skipped", r.name, r.source));
					}
					continue;
				}
				const auto hash = static_cast<std::uint32_t>(Util::Fnv1a(r.Id()) & 0xFFFFFFFF);
				for (auto& [region, preset] : r.presets) {
					Target t;
					t.tag = std::format("R_{}_{:08X}_{}", Util::SafeName(r.name).substr(0, 24), hash, Util::SafeName(region));
					t.conditions = cond;
					t.rank = a_ruleOffset + static_cast<int>(rank);
					t.presets[region] = preset;
					t.describe = std::format("rule '{}' ({}), region {}, preset {}", r.name, r.source, region, preset);
					out.push_back(std::move(t));
				}
			}
			return out;
		}

		// ------------------------------------------------------------------ Quick distribute
		struct DistTargets
		{
			std::vector<Target> bounce, collision;
			int ranks{ 0 };
		};

		// Groups in rank order; body mode groups use two ranks (weight blend for unmeasured characters, measured steps above it).
		DistTargets DistributeTargets(int a_rankBase)
		{
			DistTargets out;
			const auto act = Distribute::Active();
			if (!act.enabled) {
				return out;
			}
			auto& lib = PresetLibrary::Get();
			std::vector<const Distribute::Group*> groups;
			for (auto& g : act.groups) {
				if (g.enabled && g.HasPresets()) {
					groups.push_back(&g);
				}
			}
			std::stable_sort(groups.begin(), groups.end(), [](auto* a, auto* b) { return a->priority < b->priority; });
			const auto steps = Distribute::BodySteps();
			int rank = a_rankBase;
			for (auto* g : groups) {
				const auto cond = g->Conditions();
				if (cond.empty()) {
					if (WarnOnce("dist:" + g->name)) {
						Log::Issue(Log::Code::W112_RuleSkipped, std::format("Quick distribute group '{}' can match nobody (e.g. 'Race' without a race, or Females + sex male) - skipped", g->name));
					}
					continue;
				}
				const auto hash = static_cast<std::uint32_t>(Util::Fnv1a(g->name) & 0xFFFFFFFF);
				const auto gtag = std::format("D_{}_{:08X}", Util::SafeName(g->name).substr(0, 20), hash);
				auto hasCollision = [&](const std::string& region, const Distribute::RegionPair& p) {
					for (auto* n : { &p.low, &p.high }) {
						if (!n->empty()) {
							if (auto pr = lib.Find(region, *n); pr && !pr->collision.empty()) {
								return true;
							}
						}
					}
					return false;
				};
				// weight blend (all members; for body groups the not yet measured ones)
				Target coll;
				coll.blend = true;
				coll.conditions = cond;
				coll.rank = rank;
				coll.describe = std::format("Quick distribute '{}' (weight blend)", g->name);
				for (auto& [region, pair] : g->regions) {
					Target t;
					t.blend = true;
					t.tag = gtag + "_" + Util::SafeName(region);
					t.conditions = cond;
					t.rank = rank;
					t.presets[region] = pair.high;
					t.lowPresets[region] = pair.low;
					t.describe = std::format("Quick distribute '{}', region {}, {} ~ {} (weight blend)", g->name, region, pair.low.empty() ? "normal" : pair.low, pair.high.empty() ? "normal" : pair.high);
					out.bounce.push_back(std::move(t));
					if (hasCollision(region, pair)) {
						coll.presets[region] = pair.high;
						coll.lowPresets[region] = pair.low;
					}
				}
				if (!coll.presets.empty()) {
					out.collision.push_back(coll);
				}
				++rank;
				if (g->blend != Distribute::kBody) {
					continue;
				}
				// measured characters: region -> step -> keys, and the whole step set -> keys for collision
				std::map<std::string, std::map<int, std::vector<std::string>>> perRegion;
				std::map<std::map<std::string, int>, std::vector<std::string>> perCombo;
				int stepsN = g->steps;
				for (auto& [key, byGroup] : steps) {
					auto it = byGroup.find(g->name);
					if (it == byGroup.end()) {
						continue;
					}
					std::map<std::string, int> combo;
					for (auto& [region, st] : it->second) {
						if (!g->regions.count(region) || st.steps != g->steps) {
							continue;  // step count changed: measure again
						}
						perRegion[region][st.step].push_back(Store::ConditionFor(key));
						if (hasCollision(region, g->regions.at(region))) {
							combo[region] = st.step;
						}
					}
					if (!combo.empty()) {
						perCombo[combo].push_back(Store::ConditionFor(key));
					}
				}
				constexpr std::size_t kChunk = 100;  // keep CBPC condition lines short
				for (auto& [region, bySteps] : perRegion) {
					const auto& pair = g->regions.at(region);
					for (auto& [step, keys] : bySteps) {
						for (std::size_t c = 0; c < keys.size(); c += kChunk) {
							std::vector<std::string> part(keys.begin() + static_cast<std::ptrdiff_t>(c), keys.begin() + static_cast<std::ptrdiff_t>(std::min(keys.size(), c + kChunk)));
							Target t;
							t.blend = true;
							t.blendT = Distribute::BodyStep{ step, stepsN }.T();
							t.tag = std::format("{}_{}_S{}_{}", gtag, Util::SafeName(region), step, c / kChunk);
							t.conditions = AndConditions(cond, OrJoin(part));
							t.rank = rank;
							t.presets[region] = pair.high;
							t.lowPresets[region] = pair.low;
							t.describe = std::format("Quick distribute '{}', region {}, body step {}/{} ({} character(s))", g->name, region, step + 1, stepsN, part.size());
							out.bounce.push_back(std::move(t));
						}
					}
				}
				for (auto& [combo, keys] : perCombo) {
					// one collision file set per step combination; the average step decides the radius blend
					float sum = 0.0f;
					for (auto& [r, st] : combo) {
						sum += Distribute::BodyStep{ st, stepsN }.T();
					}
					Target t;
					t.blend = true;
					t.blendT = sum / static_cast<float>(combo.size());
					t.conditions = AndConditions(cond, OrJoin(keys));
					t.rank = rank;
					for (auto& [r, st] : combo) {
						t.presets[r] = g->regions.at(r).high;
						t.lowPresets[r] = g->regions.at(r).low;
					}
					t.describe = std::format("Quick distribute '{}' (body steps, {} character(s))", g->name, keys.size());
					out.collision.push_back(std::move(t));
				}
				++rank;
			}
			out.ranks = rank - a_rankBase;
			return out;
		}

		// ------------------------------------------------------------------ bounce files
		struct WriteState
		{
			std::set<std::string> written;  // lower case file names
			int bounce{ 0 };
			int collision{ 0 };
			int skipped{ 0 };
			int removed{ 0 };
			int changed{ 0 };  // files really (re)written - CBPC is only reloaded when something changed
			std::vector<std::string> notes;
		};

		bool WriteOurFile(const std::string& a_fileName, const std::string& a_text, WriteState& a_state)
		{
			const auto path = kPluginDir / a_fileName;
			if (!Util::IsOursOrMissing(path, kMarker)) {
				Log::Issue(Log::Code::E002_FileNotOwned, a_fileName + " exists but was not made by NBCPP - left alone");
				++a_state.skipped;
				return false;
			}
			std::string current;
			if (Util::ReadText(path, current) && current == a_text) {
				a_state.written.insert(Util::Lower(a_fileName));  // unchanged
				return true;
			}
			std::string err;
			if (!Util::WriteTextAtomic(path, a_text, err)) {
				Log::Issue(Log::Code::E003_WriteFailed, err);
				++a_state.skipped;
				return false;
			}
			a_state.written.insert(Util::Lower(a_fileName));
			++a_state.changed;
			return true;
		}

		void WriteBounce(const std::vector<Target>& a_targets, int a_managedPriority, int a_rulePriority, int a_rankManaged, WriteState& a_state)
		{
			auto& lib = PresetLibrary::Get();
			auto& data = CbpcData::Get();
			const auto& cfg = Config();

			auto baseLookup = [&](const std::string& alias, const std::string& param) { return data.BaseValue(alias, param); };
			auto baseParams = [&](const std::string& alias) { return data.BaseParams(alias); };

			// pass 1: resolve every target
			std::vector<AliasMap> resolved(a_targets.size());
			std::vector<bool> active(a_targets.size(), false);  // preset found (an empty preset = your normal values)
			std::map<std::string, std::set<std::pair<std::string, std::string>>> touched;  // region -> (alias, param)
			for (std::size_t i = 0; i < a_targets.size(); ++i) {
				const auto& t = a_targets[i];
				for (auto& [region, presetName] : t.presets) {
					if (Yield::RegionYielded(region)) {
						continue;  // 1.8: another physics mod took this body part over
					}
					if (t.blend) {
						// Quick distribute: low end / high end blended per value
						auto aliases = data.AliasesForRegion(region);
						auto resolveOne = [&](const std::string& a_name) -> AliasMap {
							if (a_name.empty()) {
								return {};  // "normal": your installed values
							}
							const auto* p = lib.Find(region, a_name);
							if (!p) {
								if (WarnOnce("preset:" + region + "/" + a_name)) {
									Log::Issue(Log::Code::W103_PresetMissing, std::format("{}/{} not found ({}) - your normal values are used instead", region, a_name, t.describe));
								}
								return {};
							}
							return Resolve::ResolveCbpc(p->cbpc, p->simple, aliases, baseLookup, baseParams).values;
						};
						auto lowIt = t.lowPresets.find(region);
						const auto lo = resolveOne(lowIt == t.lowPresets.end() ? std::string{} : lowIt->second);
						const auto hi = resolveOne(presetName);
						active[i] = true;
						std::set<std::pair<std::string, std::string>> keys;
						for (auto* m : { &lo, &hi }) {
							for (auto& [alias, params] : *m) {
								for (auto& [param, v] : params) {
									keys.insert({ alias, param });
								}
							}
						}
						for (const auto& key : keys) {
							const std::string& alias = key.first;  // plain names: no structured bindings captured by the lambda
							const std::string& param = key.second;
							auto get = [&alias, &param](const AliasMap& m) -> std::optional<Value> {
								auto a = m.find(alias);
								if (a == m.end()) {
									return std::nullopt;
								}
								auto b = a->second.find(param);
								return b == a->second.end() ? std::nullopt : std::optional<Value>(b->second);
							};
							auto base = data.BaseValue(alias, param);
							if (!base) {
								if (auto d = Resolve::KnownDefault(param)) {
									base = Value{ *d, *d };
								}
							}
							resolved[i][alias][param] = t.blendT < 0.0f ? Distribute::BlendWeight(get(lo), get(hi), base) : Distribute::BlendBody(get(lo), get(hi), base, t.blendT);
							touched[region].insert({ alias, param });
						}
						continue;
					}
					const auto* preset = lib.Find(region, presetName);
					if (!preset) {
						if (WarnOnce("preset:" + region + "/" + presetName)) {
							Log::Issue(Log::Code::W103_PresetMissing, std::format("{}/{} not found ({}) - skipped", region, presetName, t.describe));
						}
						continue;
					}
					active[i] = true;  // even an empty preset: it puts the region back to normal for these NPCs
					auto aliases = data.AliasesForRegion(region);
					auto res = Resolve::ResolveCbpc(preset->cbpc, preset->simple, aliases, baseLookup, baseParams);
					if (t.tweak) {
						Resolve::ApplySimple(res.values, *t.tweak, aliases, baseLookup, baseParams);
					}
					for (auto& s : res.skipped) {
						// normal for shared presets (your configs may not use every parameter) -> debug only
						if (WarnOnce("nobase:" + region + "/" + presetName + "/" + s)) {
							Log::Debug(std::format("{}/{}: {} uses +=, -= or x but your CBPC configs have no value for it - skipped", region, presetName, s));
						}
					}
					for (auto& [alias, params] : res.values) {
						if (!data.knownAliases.empty() && !data.knownAliases.count(alias) && WarnOnce("alias:" + alias)) {
							Log::Debug(std::format("preset {}/{}: alias '{}' is not used by your CBPC configs (harmless)", region, presetName, alias));
						}
						if (auto r = cfg.RegionForAlias(alias); r && !Util::IEquals(r->name, region) && WarnOnce("cross:" + region + "/" + presetName + "/" + alias)) {
							Log::Issue(Log::Code::W101_UnknownAlias, std::format("preset {}/{}: alias '{}' belongs to region {} - it can fight with that region's preset", region, presetName, alias, r->name));
						}
						for (auto& [param, v] : params) {
							resolved[i][alias][param] = v;
							touched[region].insert({ alias, param });
						}
					}
				}
			}

			// pass 2: every file of a region writes the same parameters (missing ones = your normal value),
			// so the highest priority file decides the whole region - no mixing of two presets.
			for (std::size_t i = 0; i < a_targets.size(); ++i) {
				const auto& t = a_targets[i];
				auto& values = resolved[i];
				if (!active[i]) {
					continue;
				}
				for (auto& [region, _] : t.presets) {
					for (auto& [alias, param] : touched[region]) {
						if (values.count(alias) && values[alias].count(param)) {
							continue;
						}
						if (auto b = data.BaseValue(alias, param)) {
							values[alias][param] = *b;
						} else if (auto d = Resolve::KnownDefault(param)) {
							values[alias][param] = { *d, *d };
						}
					}
				}

				if (values.empty()) {
					continue;  // nothing in this region is changed by any preset
				}
				int priority = t.rank == a_rankManaged ? a_managedPriority : a_rulePriority + t.rank;
				if (t.rank != a_rankManaged && priority >= a_managedPriority) {
					priority = a_managedPriority - 1;
					if (WarnOnce("prio")) {
						Log::Issue(Log::Code::W112_RuleSkipped, std::format("too many rules for [General] RulePriority {} - rules above {} share one priority; raise Priority", a_rulePriority, a_managedPriority - 1));
					}
				}
				std::ostringstream out;
				out << "# " << kMarker << " - do not edit, NBCPP rewrites or removes this file\n";
				out << "# " << t.describe << "\n";
				out << "Conditions = " << AndConditions(t.conditions, g_sceneExclusion) << "\n";
				out << "Priority = " << priority << "\n\n";
				for (auto& [alias, params] : values) {
					if (alias.find_first_of(" \t") != std::string::npos) {
						// CBPC splits lines on spaces: "NPC L PussyLag02.stiffness 5 5" would break its parser
						if (WarnOnce("space:" + alias)) {
							Log::Issue(Log::Code::W114_AliasWithSpace, std::format("alias '{}' has a space - CBPC cannot read that, NBCPP skips it (use the alias from your CBPC config, e.g. without spaces)", alias));
						}
						continue;
					}
					for (auto& [param, v] : params) {
						if (!std::isfinite(v.w100) || !std::isfinite(v.w0) || Resolve::IsGenericParam(param)) {
							continue;  // a shorthand would overwrite explicit values in CBPC
						}
						// keep CBPC stable: damping above 1 makes bones explode, negative amplitude flips forces
						const bool damping = Util::IStartsWith(param, "damping");
						const float lo = 0.0f, hi = damping ? 0.99f : std::numeric_limits<float>::max();
						if (damping || Util::IContains(param, "amplitude")) {
							Value c{ std::clamp(v.w100, lo, hi), std::clamp(v.w0, lo, hi) };
							if ((c.w100 != v.w100 || c.w0 != v.w0) && WarnOnce("clamp:" + t.tag + alias + param)) {
								Log::Issue(Log::Code::W107_ValueClamped, std::format("{}: {}.{} = {} limited to {}", t.describe, alias, param, Util::FormatFloat(v.w100), Util::FormatFloat(c.w100)));
							}
							v = c;
						}
						out << alias << "." << param << " " << Util::FormatFloat(v.w100) << " " << Util::FormatFloat(v.w0) << "\n";
					}
				}
				if (WriteOurFile("CBPConfig_NBCPP_" + t.tag + ".txt", out.str(), a_state)) {
					++a_state.bounce;
				}
			}
		}

		// ------------------------------------------------------------------ collision files
		void WriteCollision(const Store& a_store, int a_rankManaged, const std::vector<const Rule*>& a_rules, int a_ruleOffset, const std::vector<Target>& a_distTargets, WriteState& a_state)
		{
			const auto& cfg = Config();
			if (!cfg.collisionEnabled) {
				return;
			}
			auto& lib = PresetLibrary::Get();
			auto& data = CbpcData::Get();

			// combo (region -> preset, only presets with [Collision]) -> who
			auto comboOf = [&](const std::map<std::string, std::string>& a_presets) {
				std::map<std::string, std::string> combo;
				for (auto& [region, name] : a_presets) {
					if (Yield::RegionYielded(region)) {
						continue;
					}
					if (auto p = lib.Find(region, name); p && !p->collision.empty()) {
						combo[region] = name;
					}
				}
				return combo;
			};

			std::vector<Target> targets;
			// adaptive collision (shape mode): one file set per group of characters with the same adapt + presets
			const auto adapts = Shape::CollisionAdapts();
			std::set<std::string> adaptKeys;
			{
				struct Group
				{
					std::vector<std::string> conds;
					std::map<std::string, std::string> combo;
					std::shared_ptr<Shape::CollisionAdapt> adapt;
				};
				std::map<std::string, Group> groups;
				for (auto& a : adapts) {
					if (a.key.empty()) {
						continue;
					}
					std::map<std::string, std::string> combo;
					if (auto it = a_store.npcs.find(a.key); it != a_store.npcs.end()) {
						combo = comboOf(it->second.regions);
					}
					std::string gk = a.signature + "|";
					for (auto& [r, n] : combo) {
						gk += r + "=" + n + ";";
					}
					auto& grp = groups[gk];
					if (!grp.adapt) {
						grp.adapt = std::make_shared<Shape::CollisionAdapt>(a);
						grp.combo = combo;
					}
					grp.conds.push_back(Store::ConditionFor(a.key));
					adaptKeys.insert(a.key);
				}
				for (auto& [gk, grp] : groups) {
					Target t;
					t.conditions = OrJoin(grp.conds);
					t.rank = a_rankManaged;
					t.presets = grp.combo;
					t.adapt = grp.adapt;
					t.describe = grp.adapt->testK >= 0.0f ? std::format("self-test collision x{:.1f}", grp.adapt->testK) :
					                                        std::format("body-fitted collision, {} character(s)", grp.conds.size());
					targets.push_back(std::move(t));
				}
			}
			std::map<std::map<std::string, std::string>, std::vector<std::string>> managed;
			for (auto& [key, npc] : a_store.npcs) {
				if (adaptKeys.count(key)) {
					continue;  // its presets are in its adapted collision file
				}
				auto combo = comboOf(npc.regions);
				if (!combo.empty()) {
					managed[combo].push_back(Store::ConditionFor(key));
				}
			}
			for (auto& [combo, conds] : managed) {
				Target t;
				t.conditions = OrJoin(conds);
				t.rank = a_rankManaged;
				t.presets = combo;
				t.describe = std::format("{} NPC assignment(s)", conds.size());
				targets.push_back(std::move(t));
			}
			if (cfg.rulesEnabled) {
				for (std::size_t rank = 0; rank < a_rules.size(); ++rank) {
					const auto& r = *a_rules[rank];
					auto combo = comboOf(r.presets);
					if (combo.empty()) {
						continue;
					}
					const auto cond = r.IsRuntime() ? RuntimeConditions(r) : r.NativeConditions();
					if (cond.empty() || cond == kNeverCondition) {
						continue;
					}
					Target t;
					t.conditions = cond;
					t.rank = a_ruleOffset + static_cast<int>(rank);
					t.presets = combo;
					t.describe = std::format("rule '{}' ({})", r.name, r.source);
					targets.push_back(std::move(t));
				}
			}
			for (auto& d : a_distTargets) {
				targets.push_back(d);
			}
			if (targets.empty()) {
				return;
			}

			std::vector<const Cbpc::CollisionFile*> sources;
			for (auto& c : data.collision) {
				if (!c.ours) {
					sources.push_back(&c);
				}
			}
			if (sources.empty()) {
				if (WarnOnce("nocollision")) {
					Log::Issue(Log::Code::E017_CollisionConfig, "no CBPCollisionConfig*.txt found - collision presets do nothing");
				}
				return;
			}

			std::map<std::string, std::string> sourceText;
			for (auto& t : targets) {
				// Quick distribute: radius factor of the low end / high end preset of a node's region
				auto endFactor = [&](const std::string& node, bool high) -> float {
					auto region = cfg.RegionForCollisionNode(node);
					if (!region) {
						return 1.0f;
					}
					const auto& m = high ? t.presets : t.lowPresets;
					auto it = m.find(region->name);
					if (it == m.end() || it->second.empty()) {
						return 1.0f;
					}
					auto p = lib.Find(it->first, it->second);
					return p ? Resolve::CollisionRadiusFactor(p->collision, node) : 1.0f;
				};
				auto factor = [&](const std::string& node) -> float {
					auto region = cfg.RegionForCollisionNode(node);
					if (!region) {
						return 1.0f;
					}
					auto it = t.presets.find(region->name);
					if (it == t.presets.end()) {
						return 1.0f;
					}
					auto p = lib.Find(it->first, it->second);
					return p ? Resolve::CollisionRadiusFactor(p->collision, node) : 1.0f;
				};
				std::string comboText;
				for (auto& [region, name] : t.presets) {
					comboText += region + "=" + name + ";";
				}
				for (auto& [region, name] : t.lowPresets) {
					comboText += region + "<" + name + ";";
				}
				for (auto* src : sources) {
					auto& text = sourceText[src->file];
					if (text.empty() && !Util::ReadText(src->path, text)) {
						Log::Issue(Log::Code::E017_CollisionConfig, "cannot read " + src->file);
						continue;
					}
					// keep CBPC's own order: managed above rules, conditional files above the base file
					const int srcOffset = src->isBase ? 0 : 1 + std::clamp(src->priority, 0, 98);
					const int priority = cfg.collisionPriority + (t.rank + 1) * 100 + srcOffset;
					const auto conditions = AndConditions(src->isBase ? t.conditions : AndConditions(src->cond.text, t.conditions), g_sceneExclusion);
					const auto header = std::format("# {} - do not edit, NBCPP rewrites or removes this file\n# copy of {} for {} ({})", kMarker, src->file, t.describe, comboText);
					Cbpc::CollisionResult res;
					std::string adaptSig;
					if (t.blend) {
						const float bt = t.blendT;
						adaptSig = std::format("blend{:.3f}", bt);
						res = Cbpc::BuildCollisionCopyEx(text, header, conditions, priority,
							[&endFactor, bt](const std::string& node, int g, int gs, float&, float&, float&, float& r) {
								const float lo = endFactor(node, false), hi = endFactor(node, true);
								float k = 1.0f;
								if (bt >= 0.0f) {
									k = lo + (hi - lo) * bt;
								} else if (gs >= 2) {
									k = g == 0 ? lo : hi;  // "weight 0 | weight 100"
								} else {
									k = (lo + hi) * 0.5f;  // a single value for every weight: middle
								}
								r *= k;
							});
					} else if (t.adapt) {
						auto adapt = t.adapt;
						adaptSig = adapt->signature;
						res = Cbpc::BuildCollisionCopyEx(text, header, conditions, priority,
							[&factor, adapt](const std::string& node, int g, int gs, float& x, float& y, float& z, float& r) {
								Shape::TransformSphere(*adapt, node, g, gs, x, y, z, r);
								r *= factor(node);
							});
					} else {
						res = Cbpc::BuildCollisionCopy(text, header, conditions, priority, factor);
					}
					if (res.malformed > 0) {
						static std::set<std::string> warned;  // once per source file per session
						if (warned.insert(Util::Lower(src->file)).second) {
							Log::Issue(Log::Code::W123_CollisionNumbers, std::format("{}: {} sphere line(s) CBPC cannot read (decimal comma?), left out of NBCPP's copies. First: {}",
								src->file, res.malformed, res.firstMalformed));
						}
					}
					const auto name = std::format("CBPCollisionConfig_NBCPP_{:016X}.txt", Util::Fnv1a(src->file + "|" + t.conditions + "|" + comboText + "|" + std::to_string(t.rank) + "|" + adaptSig));
					if (WriteOurFile(name, res.text, a_state)) {
						++a_state.collision;
					}
				}
			}
		}

		void RemoveStale(WriteState& a_state)
		{
			std::error_code ec;
			std::vector<std::filesystem::path> stale;
			for (std::filesystem::directory_iterator it(kPluginDir, ec), end; !ec && it != end; it.increment(ec)) {
				const auto lower = Util::Lower(it->path().filename().string());
				if (IsOurFileName(lower) && !a_state.written.count(lower) &&
					Util::ReadFirstLine(it->path()).find(kMarker) != std::string::npos) {
					stale.push_back(it->path());
				}
			}
			for (auto& p : stale) {
				std::error_code rec;
				if (std::filesystem::remove(p, rec)) {
					++a_state.removed;
					Log::Debug("removed " + p.filename().string());
				} else {
					Log::Issue(Log::Code::E003_WriteFailed, "cannot remove " + p.filename().string() + ": " + rec.message());
				}
			}
		}

		// ------------------------------------------------------------------ runtime rules
		std::atomic<bool> g_registered{ false };

		bool HasRuntimeRules()
		{
			auto& store = Store::Get();
			std::lock_guard g(store.lock);
			for (auto& r : store.rules) {
				if (r.IsRuntime() && RuleActive(store, r)) {
					return true;
				}
			}
			return false;
		}

		void ScheduleRuntime(RE::Actor* a_actor, float a_delay)
		{
			if (!a_actor) {
				return;
			}
			const auto id = a_actor->GetFormID();
			Scheduler::Schedule(std::format("rt:{:08X}", id), a_delay, [id]() {
				if (auto actor = RE::TESForm::LookupByID<RE::Actor>(id)) {
					EvaluateRuntime(actor);
				}
			});
		}

		// thread safe (also called from Papyrus callbacks). Apply also updates SMP of loaded NPCs.
		void MembershipChanged(RE::FormID)
		{
			Request(1.5f);
		}

		class LoadSink : public RE::BSTEventSink<RE::TESObjectLoadedEvent>
		{
		public:
			static LoadSink* Get()
			{
				static LoadSink s;
				return &s;
			}
			RE::BSEventNotifyControl ProcessEvent(const RE::TESObjectLoadedEvent* a_event, RE::BSTEventSource<RE::TESObjectLoadedEvent>*) override
			{
				NBCPP_TRY_BEGIN
				const auto& cfg = Config();
				if (a_event && a_event->loaded && cfg.enabled && cfg.rulesEnabled && HasRuntimeRules()) {
					if (auto actor = RE::TESForm::LookupByID<RE::Actor>(a_event->formID)) {
						ScheduleRuntime(actor, cfg.runtimeRuleDelaySeconds);
					}
				}
				NBCPP_TRY_END("runtime rule load event")
				return RE::BSEventNotifyControl::kContinue;
			}
		};
	}

	// ====================================================================== public

	std::string ApplyAll(bool a_forceReload)
	{
		std::string msg;
		const auto started = std::chrono::steady_clock::now();
		NBCPP_TRY_BEGIN
		auto& store = Store::Get();
		std::lock_guard g(store.lock);
		const auto& cfg = Config();
		g_sceneExclusion = Scenes::PreNbcppExclusion();  // OStim scene characters with pre-NBCPP physics

		if (Env::OldNbppLoaded() && WarnOnce("oldnbpp")) {
			Log::Issue(Log::Code::W110_OldNbppActive, "NBPP.dll (the old mod) is also active - disable it in your mod manager, both change the same physics");
		}
		if (WarnOnce("oldnbppfiles")) {
			std::error_code ec;
			int old = 0;
			for (std::filesystem::directory_iterator it(kPluginDir, ec), end; !ec && it != end; it.increment(ec)) {
				const auto lower = Util::Lower(it->path().filename().string());
				if (lower.starts_with("cbpconfig_nbpp_") && lower.ends_with(".txt") && Util::ReadFirstLine(it->path()).find("NBPP generated") != std::string::npos) {
					++old;
				}
			}
			if (old > 0) {
				Log::Issue(Log::Code::W110_OldNbppActive, std::format("{} CBPConfig_NBPP_*.txt file(s) of the old NBPP mod still active - they fight with NBCPP. Settings > 'Remove old NBPP files'", old));
			}
		}

		if (store.dirty) {
			std::string saveMsg;
			if (!store.SaveManaged(saveMsg)) {
				SetStatus(saveMsg);
				return saveMsg;
			}
			store.dirty = false;
		}

		WriteState state;
		if (cfg.enabled) {
			const auto rules = OrderedRules(store);
			{
				// futa filters in use: NBCPP re-applies when a new futa character is found
				bool used = false;
				for (auto* r : rules) {
					used |= r->futa != 0;
				}
				for (auto& g : Distribute::Active().groups) {
					used |= g.enabled && g.futa != 0;
				}
				Futa::SetUsed(used);
			}
			const int ruleCount = cfg.rulesEnabled ? static_cast<int>(rules.size()) : 0;
			// Quick distribute sits above the rules ("wins over Rules", default) or below them; NPC assignments stay on top
			const bool distOverRules = Distribute::Active().overRules;
			int distBase = distOverRules ? ruleCount : 0;
			auto dist = DistributeTargets(distBase);
			const int ruleOffset = distOverRules ? 0 : dist.ranks;
			const int rankManaged = ruleCount + dist.ranks + 1;
			auto targets = BounceTargets(store, rankManaged, rules, ruleOffset);
			for (auto& t : dist.bounce) {
				targets.push_back(std::move(t));
			}
			WriteBounce(targets, cfg.priority, cfg.rulePriority, rankManaged, state);
			WriteCollision(store, rankManaged, rules, ruleOffset, dist.collision, state);
		}
		RemoveStale(state);

		std::string cbpcPart;
		const bool somethingChanged = state.changed > 0 || state.removed > 0;
		if (auto cbpc = CBPC::GetInterface()) {
			if ((somethingChanged || a_forceReload) && !g_bypassHold && Scenes::HoldCbpcReload()) {
				// "Complete ignore NBCPP in OStim scenes": the files are written, CBPC reloads when the scene ends
				g_heldReload = true;
				cbpcPart = std::format("CBPC: {} changed, {} removed - the reload waits until the OStim scene ends (complete ignore in scenes).", state.changed, state.removed);
				Notify::SendGlobal(Notify::Type::Reload, "NBCPP: saved - CBPC reloads after the OStim scene");
			} else if (somethingChanged || a_forceReload) {
				// a CBPC reload resets every CBPC bone for a moment (small twitch) - only when needed
				g_heldReload = false;
				cbpc->ReloadConfig();
				Perf::CountCbpcReload();
				Notify::SendGlobal(Notify::Type::Reload, std::format("NBCPP: CBPC reloaded ({} file(s) changed, {} removed)", state.changed, state.removed));
				if (auto pc = RE::PlayerCharacter::GetSingleton(); pc && !g_bypassHold && Scenes::InScene(pc->GetFormID())) {
					// a reload in a scene resets the CBPC bones (erect schlong, breasts ...) for a moment
					Notify::SendGlobal(Notify::Type::Reload, "NBCPP: Apply during a scene - CBPC physics reset for a moment. Change presets outside scenes to avoid it.");
					Log::Info("Apply: CBPC reloaded during an OStim scene (physics reset for a moment)");
				}
				cbpcPart = cfg.enabled ?
				               std::format("CBPC: {} physics + {} collision file(s), {} changed, {} removed - reloaded.", state.bounce, state.collision, state.changed, state.removed) :
				               std::format("NBCPP is OFF: {} file(s) removed, CBPC reloaded with your normal setup.", state.removed);
			} else {
				cbpcPart = std::format("CBPC: {} physics + {} collision file(s), nothing changed - no reload (no twitch).", state.bounce, state.collision);
			}
		} else {
			Log::Issue(Log::Code::E001_CBPCNotFound, "CBPC API not found - type 'cbpc reload' in the console");
			cbpcPart = std::format("CBPC not found: {} file(s) written, {} removed. Type 'cbpc reload' in the console.", state.bounce + state.collision, state.removed);
		}
		if (state.skipped) {
			cbpcPart += std::format(" {} skipped (see log).", state.skipped);
		}
		msg = cbpcPart + " " + SMP::ApplyAll();
		store.lastStatus = msg;
		Log::Info("Apply: " + msg);
		NBCPP_TRY_END("Apply::ApplyAll")
		Perf::RecordApplyMs(std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - started).count());
		if (msg.empty()) {
			msg = "Apply failed - see NBCPP.log";
		}
		SetStatus(msg);
		return msg;
	}

	void ApplySceneSwitch()
	{
		g_bypassHold = true;
		const auto msg = ApplyAll(true);
		g_bypassHold = false;
		Log::Info("Scenes: " + msg);
	}

	void ReleaseHeldReload()
	{
		if (g_heldReload.exchange(false)) {
			Scheduler::Schedule("apply:held", 0.5f, []() {
				Log::Info("Apply: the OStim scene ended - the held CBPC reload runs now");
				ApplyAll(true);
			});
		}
	}

	void Request(float a_delaySeconds)
	{
		Scheduler::Schedule("apply", a_delaySeconds, []() { ApplyAll(); });
	}

	void NotifyEdited()
	{
		const auto& cfg = Config();
		if (cfg.autoApply) {
			Request(static_cast<float>(std::max(cfg.autoApplyDelayMs, 100)) / 1000.0f);
		}
	}

	std::string SetEnabled(bool a_enabled)
	{
		Config().enabled = a_enabled;
		std::string msg;
		if (!SaveUserSettings(msg)) {
			Log::Issue(Log::Code::E003_WriteFailed, "Settings.ini: " + msg);
		}
		Log::Info(a_enabled ? "NBCPP enabled" : "NBCPP disabled (back to your normal physics)");
		Request(0.0f);
		Shape::Reevaluate();  // shape CBPC profiles off / on again
		Engine::ReapplyAll();  // engine-per-region overrides off / on again
		if (!a_enabled) {
			Scenes::EndAll();
		}
		return a_enabled ? "NBCPP enabled - applying." : "NBCPP disabled - removing its files.";
	}

	void ToggleEnabled()
	{
		auto msg = SetEnabled(!Config().enabled);
		// on-screen message through Papyrus Debug.Notification (works with every CommonLib version)
		auto args = RE::MakeFunctionArguments(RE::BSFixedString(Config().enabled ? "NBCPP: ON" : "NBCPP: OFF (normal physics)"));
		Papyrus::Call("Debug", "Notification", args, [](const RE::BSScript::Variable&) {});
		(void)msg;
	}

	std::string RemoveOldNbppFiles()
	{
		int removed = 0, kept = 0;
		std::error_code ec;
		std::vector<std::filesystem::path> found;
		for (std::filesystem::directory_iterator it(kPluginDir, ec), end; !ec && it != end; it.increment(ec)) {
			const auto lower = Util::Lower(it->path().filename().string());
			if (lower.starts_with("cbpconfig_nbpp_") && lower.ends_with(".txt")) {
				found.push_back(it->path());
			}
		}
		for (auto& p : found) {
			if (Util::ReadFirstLine(p).find("NBPP generated") == std::string::npos) {
				++kept;
				continue;
			}
			std::error_code rec;
			if (std::filesystem::remove(p, rec)) {
				++removed;
			} else {
				++kept;
			}
		}
		if (removed) {
			if (auto cbpc = CBPC::GetInterface()) {
				cbpc->ReloadConfig();
			}
		}
		auto msg = std::format("Old NBPP files: {} removed, {} left (not made by NBPP or locked).", removed, kept);
		if (removed && !Env::OldNbppLoaded()) {
			msg += " Note: with MO2 they may still be in the NBPP mod folder or overwrite; disable the old NBPP mod.";
		}
		Log::Info(msg);
		return msg;
	}

	std::vector<std::string> GeneratedFiles()
	{
		std::vector<std::string> out;
		std::error_code ec;
		for (std::filesystem::directory_iterator it(kPluginDir, ec), end; !ec && it != end; it.increment(ec)) {
			auto name = it->path().filename().string();
			if (IsOurFileName(Util::Lower(name))) {
				out.push_back(name);
			}
		}
		std::sort(out.begin(), out.end());
		return out;
	}

	void Init()
	{
		if (!g_registered.exchange(true)) {
			if (auto holder = RE::ScriptEventSourceHolder::GetSingleton()) {
				holder->AddEventSink<RE::TESObjectLoadedEvent>(LoadSink::Get());
			}
		}
	}

	void OnGameLoaded()
	{
		NBCPP_TRY_BEGIN
		RuntimeCache::Clear();
		ApplyAll();  // presets may have been edited outside the game
		const auto& cfg = Config();
		if (cfg.enabled && cfg.rulesEnabled && HasRuntimeRules()) {
			if (auto lists = RE::ProcessLists::GetSingleton()) {
				for (auto& h : lists->highActorHandles) {
					if (auto a = h.get().get()) {
						ScheduleRuntime(a, cfg.runtimeRuleDelaySeconds);
					}
				}
			}
			ScheduleRuntime(RE::PlayerCharacter::GetSingleton(), cfg.runtimeRuleDelaySeconds);
		}
		NBCPP_TRY_END("Apply::OnGameLoaded")
	}

	void EvaluateRuntime(RE::Actor* a_actor)
	{
		NBCPP_TRY_BEGIN
		const auto& cfg = Config();
		if (!a_actor || !cfg.enabled || !cfg.rulesEnabled) {
			return;
		}
		struct Check
		{
			std::string id;
			bool native{ false };
			std::optional<float> wMin, wMax;
			std::optional<BodyMorphCond> morph;
		};
		std::vector<Check> checks;
		{
			auto& store = Store::Get();
			std::lock_guard g(store.lock);
			for (auto& r : store.rules) {
				if (!r.IsRuntime() || !RuleActive(store, r)) {
					continue;
				}
				Check c;
				c.id = r.Id();
				c.native = Evaluate(ParseConditions(r.NativeConditions()), a_actor) == Tri::True;
				c.wMin = r.weightMin;
				c.wMax = r.weightMax;
				c.morph = r.bodyMorph;
				checks.push_back(std::move(c));
			}
		}
		if (checks.empty()) {
			return;
		}
		float weight = 50.0f;
		if (auto base = a_actor->GetActorBase()) {
			weight = base->weight;
		}
		const auto actorId = a_actor->GetFormID();
		const bool morphAvailable = cfg.bodyMorphRules && Env::ScriptExists("NiOverride");

		for (auto& c : checks) {
			bool match = c.native;
			if (match && c.wMin && weight < *c.wMin) {
				match = false;
			}
			if (match && c.wMax && weight > *c.wMax) {
				match = false;
			}
			if (match && c.morph) {
				if (!morphAvailable) {
					if (WarnOnce("morph")) {
						Log::Issue(Log::Code::W111_MorphUnavailable, cfg.bodyMorphRules ?
						                                                 "rules with bodyMorph need RaceMenu/NiOverride (NiOverride.pex not found) - those rules match nobody" :
						                                                 "[Rules] BodyMorphRules = false - rules with bodyMorph match nobody");
					}
					match = false;
				} else {
					auto morph = c.morph;
					auto id = c.id;
					RE::TESObjectREFR* ref = a_actor;
					auto args = RE::MakeFunctionArguments(std::move(ref), RE::BSFixedString(morph->morph));
					const bool queued = Papyrus::Call("NiOverride", "GetMorphValue", args, [id, actorId, morph](const RE::BSScript::Variable& r) {
						float v = 0.0f;
						bool ok = true;
						if (r.IsFloat()) {
							v = r.GetFloat();
						} else if (r.IsInt()) {
							v = static_cast<float>(r.GetSInt());
						} else {
							ok = false;
						}
						if (!ok && WarnOnce("morphcall")) {
							Log::Issue(Log::Code::W111_MorphUnavailable, "NiOverride.GetMorphValue gave no value - is RaceMenu installed? bodyMorph rules match nobody");
						}
						const bool m = ok && v >= morph->min && v <= morph->max;
						if (RuntimeCache::Set(id, actorId, m)) {
							Log::Debug(std::format("runtime rule {}: {:08X} {} (morph {} = {})", id, actorId, m ? "matches" : "no longer matches", morph->morph, v));
							MembershipChanged(actorId);
						}
					});
					if (!queued && RuntimeCache::Set(c.id, actorId, false)) {
						MembershipChanged(actorId);
					}
					continue;  // decided in the callback
				}
			}
			if (RuntimeCache::Set(c.id, actorId, match)) {
				Log::Debug(std::format("runtime rule {}: {:08X} {} (weight {})", c.id, actorId, match ? "matches" : "no longer matches", weight));
				MembershipChanged(actorId);
			}
		}
		NBCPP_TRY_END("Apply::EvaluateRuntime")
	}

	std::string LastStatus()
	{
		std::lock_guard l(g_statusLock);
		return g_lastStatus;
	}
}
