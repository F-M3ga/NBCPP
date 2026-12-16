#include "Shape.h"
#include "Yield.h"

#include <condition_variable>

#include "Apply.h"
#include "BodyMesh.h"
#include "Backup.h"
#include "Notify.h"
#include "CbpcData.h"
#include "Config.h"
#include "Data.h"
#include "Game.h"
#include "Integrations.h"
#include "Log.h"
#include "Papyrus.h"
#include "Presets.h"
#include "Resolve.h"
#include "SMP.h"
#include "Skee.h"
#include "Util.h"

namespace NBCPP::Shape
{
	const char* ZoneName(int a_zone)
	{
		static const char* names[] = { "Breasts", "Butt", "Belly", "Thighs", "Schlong" };
		return a_zone >= 0 && a_zone < kZones ? names[a_zone] : "?";
	}

	const char* DefaultRegion(int a_zone)
	{
		static const char* names[] = { "Breasts", "Butt", "Belly", "Legs", "Genitals" };
		return a_zone >= 0 && a_zone < kZones ? names[a_zone] : "";
	}

	int StepsFor(const Settings& a_s, int a_zone)
	{
		const int z = a_zone >= 0 && a_zone < kZones ? a_s.zones[static_cast<std::size_t>(a_zone)].steps : 0;
		return std::clamp(z > 0 ? z : a_s.steps, 1, 50);
	}

	float TFor(float a_size, float a_smallAt, float a_largeAt)
	{
		if (a_size < 0.0f) {
			return -1.0f;
		}
		if (a_largeAt - a_smallAt < 1e-4f) {
			return a_size >= a_largeAt ? 1.0f : 0.0f;
		}
		return std::clamp((a_size - a_smallAt) / (a_largeAt - a_smallAt), 0.0f, 1.0f);
	}

	namespace
	{
		using Clock = std::chrono::steady_clock;
		const std::filesystem::path kShapeIni = kRootDir / "Shape.ini";
		constexpr std::string_view kProfilePrefix = "cbpcbounceinterpolationconfig_nbcpp_";

		// ------------------------------------------------------------ settings
		std::mutex g_cfgLock;
		Settings g_cfg;

		std::string Bool(bool b) { return b ? "true" : "false"; }

		std::string ToIni(const Settings& s)
		{
			std::ostringstream o;
			o << "; " << kUserMarker << " - NBCPP shape mode (menu: Shape). Survives updates.\n";
			o << "[Shape]\nEnabled = " << Bool(s.enabled) << "\nSteps = " << s.steps << "\nPlayer = " << Bool(s.player) << "\nNPCs = " << Bool(s.npcs)
			  << "\nRadius = " << Util::FormatFloat(s.radius) << "\nMaxActors = " << s.maxActors << "\nScanSeconds = " << Util::FormatFloat(s.scanSeconds)
			  << "\nYieldToShapePhysics = " << Bool(s.yieldToShapePhysics) << "\nMeasureWorn = " << Bool(s.measureWorn)
			  << "\nZoneThreshold = " << Util::FormatFloat(s.zoneThreshold) << "\nForceFallback = " << Bool(s.forceFallback)
			  << "\nAdaptiveCollision = " << (s.collisionMode == 0 ? "Off" : s.collisionMode == 1 ? "Size" : "Fit") << "\nCollisionMin = " << Util::FormatFloat(s.collisionMinK)
			  << "\nCollisionMax = " << Util::FormatFloat(s.collisionMaxK) << "\nCollisionUpdateSeconds = " << Util::FormatFloat(s.collisionDelay) << "\n";
			for (int z = 0; z < kZones; ++z) {
				const auto& c = s.zones[static_cast<std::size_t>(z)];
				o << "\n[Zone." << ZoneName(z) << "]\nEnabled = " << Bool(c.enabled) << "\nRegion = " << c.region << "\nSmall = " << c.small
				  << "\nLarge = " << c.large << "\nAutoThresholds = " << Bool(c.autoThresholds) << "\nSmallAt = " << Util::FormatFloat(c.smallAt)
				  << "\nLargeAt = " << Util::FormatFloat(c.largeAt) << "\nSteps = " << c.steps << "\nCBPC = " << Bool(c.cbpc) << "\nSMP = " << Bool(c.smp) << "\n";
			}
			o << "\n[Fallback]\n; body file = Breasts, Butt, Belly, Thighs, Schlong (0 = small .. 1 = large, -1 = measure)\n";
			for (auto& [file, v] : s.fallback) {
				o << file << " = ";
				for (int z = 0; z < kZones; ++z) {
					o << (z ? ", " : "") << Util::FormatFloat(v[static_cast<std::size_t>(z)]);
				}
				o << "\n";
			}
			return o.str();
		}

		Settings Defaults()
		{
			Settings s;
			for (int z = 0; z < kZones; ++z) {
				s.zones[static_cast<std::size_t>(z)].region = DefaultRegion(z);
			}
			return s;
		}

		Settings FromIni(const std::filesystem::path& a_path)
		{
			Settings s = Defaults();
			bool opened = false;
			auto entries = Util::ParseIni(a_path, &opened);
			if (!opened) {
				return s;
			}
			auto f = [](const std::string& v, float d) {
				float x{};
				return Util::ParseFloat(Util::Trim(v), x) && std::isfinite(x) ? x : d;
			};
			auto i = [&](const std::string& v, int d) { return static_cast<int>(f(v, static_cast<float>(d))); };
			for (auto& e : entries) {
				const auto& k = e.key;
				if (Util::IEquals(e.section, "Shape")) {
					if (Util::IEquals(k, "Enabled")) s.enabled = Util::ParseBool(e.value, false);
					else if (Util::IEquals(k, "Steps")) s.steps = std::clamp(i(e.value, 10), 1, 50);
					else if (Util::IEquals(k, "Player")) s.player = Util::ParseBool(e.value, true);
					else if (Util::IEquals(k, "NPCs")) s.npcs = Util::ParseBool(e.value, true);
					else if (Util::IEquals(k, "Radius")) s.radius = std::clamp(f(e.value, 3000), 200.0f, 20000.0f);
					else if (Util::IEquals(k, "MaxActors")) s.maxActors = std::clamp(i(e.value, 20), 1, 100);
					else if (Util::IEquals(k, "ScanSeconds")) s.scanSeconds = std::clamp(f(e.value, 5), 1.0f, 120.0f);
					else if (Util::IEquals(k, "YieldToShapePhysics")) s.yieldToShapePhysics = Util::ParseBool(e.value, true);
					else if (Util::IEquals(k, "MeasureWorn")) s.measureWorn = Util::ParseBool(e.value, false);
					else if (Util::IEquals(k, "ZoneThreshold")) s.zoneThreshold = std::clamp(f(e.value, 0.3f), 0.05f, 0.95f);
					else if (Util::IEquals(k, "ForceFallback")) s.forceFallback = Util::ParseBool(e.value, false);
					else if (Util::IEquals(k, "AdaptiveCollision")) {
						const auto v = Util::Trim(e.value);
						s.collisionMode = Util::IEquals(v, "Off") || v == "0" ? 0 : Util::IEquals(v, "Size") || v == "1" ? 1 : 2;
					} else if (Util::IEquals(k, "CollisionMin")) s.collisionMinK = std::clamp(f(e.value, 0.6f), 0.1f, 1.0f);
					else if (Util::IEquals(k, "CollisionMax")) s.collisionMaxK = std::clamp(f(e.value, 1.8f), 1.0f, 4.0f);
					else if (Util::IEquals(k, "CollisionUpdateSeconds")) s.collisionDelay = std::clamp(f(e.value, 15.0f), 3.0f, 600.0f);
				} else if (Util::IStartsWith(e.section, "Zone.")) {
					const auto name = e.section.substr(5);
					for (int z = 0; z < kZones; ++z) {
						if (!Util::IEquals(name, ZoneName(z))) {
							continue;
						}
						auto& c = s.zones[static_cast<std::size_t>(z)];
						if (Util::IEquals(k, "Enabled")) c.enabled = Util::ParseBool(e.value, false);
						else if (Util::IEquals(k, "Region") && !Util::Trim(e.value).empty()) c.region = Util::Trim(e.value);
						else if (Util::IEquals(k, "Small")) c.small = Util::Trim(e.value);
						else if (Util::IEquals(k, "Large")) c.large = Util::Trim(e.value);
						else if (Util::IEquals(k, "AutoThresholds")) c.autoThresholds = Util::ParseBool(e.value, true);
						else if (Util::IEquals(k, "SmallAt")) c.smallAt = f(e.value, 0);
						else if (Util::IEquals(k, "LargeAt")) c.largeAt = f(e.value, 0);
						else if (Util::IEquals(k, "Steps")) c.steps = std::clamp(i(e.value, 0), 0, 50);
						else if (Util::IEquals(k, "CBPC")) c.cbpc = Util::ParseBool(e.value, true);
						else if (Util::IEquals(k, "SMP")) c.smp = Util::ParseBool(e.value, true);
					}
				} else if (Util::IEquals(e.section, "Fallback")) {
					auto parts = Util::SplitList(e.value);
					std::array<float, kZones> v{ -1, -1, -1, -1, -1 };
					for (std::size_t z = 0; z < parts.size() && z < static_cast<std::size_t>(kZones); ++z) {
						v[z] = std::clamp(f(parts[z], -1), -1.0f, 1.0f);
					}
					if (!Util::Trim(k).empty()) {
						s.fallback[Util::Lower(Util::Trim(k))] = v;
					}
				}
			}
			return s;
		}

		void SaveNow()
		{
			std::string text;
			{
				std::lock_guard l(g_cfgLock);
				text = ToIni(g_cfg);
			}
			std::string err;
			if (Util::IsOursOrMissing(kShapeIni, kUserMarker) && !Util::WriteTextAtomic(kShapeIni, text, err)) {
				Log::Issue(Log::Code::E003_WriteFailed, "Shape.ini: " + err);
			} else {
				Backup::Request(Backup::Trigger::Settings, "shape settings");
			}
		}

		// ------------------------------------------------------------ RaceMenu morph interface
		SKEE::IBodyMorphInterface* g_skee{ nullptr };

		struct MorphCollector : SKEE::IBodyMorphInterface::MorphValueVisitor
		{
			std::map<std::string, float> values;
			void Visit(RE::TESObjectREFR*, const char* a_name, const char*, float a_value) override
			{
				if (a_name && std::isfinite(a_value)) {
					values[Util::Lower(a_name)] += a_value;
				}
			}
		};

		// ------------------------------------------------------------ body cache (worker thread)
		struct Body
		{
			enum class State { Loading, Ready, Failed } state{ State::Loading };
			BodyMesh::Nif low, high;
			BodyMesh::Tri tri;
			const BodyMesh::Shape* lowShape{ nullptr };
			const BodyMesh::Shape* highShape{ nullptr };
			const std::map<std::string, BodyMesh::Morph>* morphs{ nullptr };
			std::string status;
			std::set<RE::FormID> users;
		};
		std::mutex g_bodyLock;
		std::map<std::string, std::shared_ptr<Body>> g_bodies;  // low nif path (lower) -> body

		// one worker thread for all file reading / measuring
		std::mutex g_jobLock;
		std::condition_variable g_jobCv;
		std::deque<std::function<void()>> g_jobs;
		std::atomic<bool> g_workerStarted{ false };

		void Worker()
		{
			for (;;) {
				std::function<void()> job;
				{
					std::unique_lock l(g_jobLock);
					g_jobCv.wait(l, [] { return !g_jobs.empty(); });
					job = std::move(g_jobs.front());
					g_jobs.pop_front();
				}
				NBCPP_TRY_BEGIN
				job();
				NBCPP_TRY_END("shape worker")
			}
		}

		void PostJob(std::function<void()> a_job)
		{
			if (!g_workerStarted.exchange(true)) {
				std::thread(Worker).detach();
			}
			{
				std::lock_guard l(g_jobLock);
				if (g_jobs.size() > 400) {
					return;  // never pile up
				}
				g_jobs.push_back(std::move(a_job));
			}
			g_jobCv.notify_one();
		}

		std::filesystem::path DiskPath(const std::string& a_meshRel)
		{
			auto rel = a_meshRel;
			std::replace(rel.begin(), rel.end(), '/', '\\');
			if (Util::IStartsWith(rel, "meshes\\")) {
				rel = rel.substr(7);
			}
			return std::filesystem::path("Data") / "meshes" / rel;
		}

		std::shared_ptr<Body> LoadBody(const std::string& a_low, const std::string& a_high)
		{
			auto body = std::make_shared<Body>();
			std::vector<std::uint8_t> bytes;
			if (!BodyMesh::ReadFile(DiskPath(a_low), bytes)) {
				body->state = Body::State::Failed;
				body->status = "body mesh not found as loose file (in a BSA?) - use the fallback mapping";
				return body;
			}
			body->low = BodyMesh::ReadNif(bytes);
			if (!body->low.error.empty()) {
				body->state = Body::State::Failed;
				body->status = "cannot read mesh: " + body->low.error;
				return body;
			}
			body->lowShape = BodyMesh::BodyShape(body->low);
			if (!body->lowShape) {
				body->state = Body::State::Failed;
				body->status = "mesh has no breast/butt/belly/thigh bones";
				return body;
			}
			if (!a_high.empty() && BodyMesh::ReadFile(DiskPath(a_high), bytes)) {
				body->high = BodyMesh::ReadNif(bytes);
				for (auto& s : body->high.shapes) {
					if (s.name == body->lowShape->name && s.verts.size() == body->lowShape->verts.size()) {
						body->highShape = &s;
					}
				}
			}
			// morphs: BODYTRI from the nif, else <name>.tri next to it
			std::string triRel = body->low.bodyTri;
			if (triRel.empty()) {
				auto stem = a_low.substr(0, a_low.size() - 4);
				if (stem.ends_with("_0") || stem.ends_with("_1")) {
					stem.resize(stem.size() - 2);
				}
				triRel = stem + ".tri";
			}
			std::string triNote = "no .tri (morphs not counted)";
			if (BodyMesh::ReadFile(DiskPath(triRel), bytes)) {
				body->tri = BodyMesh::ReadTri(bytes);
				if (body->tri.error.empty()) {
					auto it = body->tri.shapes.find(body->lowShape->name);
					if (it == body->tri.shapes.end() && body->tri.shapes.size() == 1) {
						it = body->tri.shapes.begin();
					}
					if (it != body->tri.shapes.end()) {
						body->morphs = &it->second;
						triNote = std::format("tri {} morphs", it->second.size());
					} else {
						triNote = "tri has no shape '" + body->lowShape->name + "'";
					}
				} else {
					triNote = "tri: " + body->tri.error;
				}
			}
			body->status = std::format("ok: '{}' {} verts{}, {}", body->lowShape->name, body->lowShape->verts.size(), body->highShape ? ", _0/_1 weight blend" : ", single mesh", triNote);
			body->state = Body::State::Ready;
			return body;
		}

		std::shared_ptr<Body> GetBody(const std::string& a_key, const std::string& a_low, const std::string& a_high, RE::FormID a_user)
		{
			std::shared_ptr<Body> body;
			{
				std::lock_guard l(g_bodyLock);
				if (auto it = g_bodies.find(a_key); it != g_bodies.end()) {
					body = it->second;
				}
			}
			if (!body) {
				body = LoadBody(a_low, a_high);
				std::lock_guard l(g_bodyLock);
				g_bodies[a_key] = body;
				if (body->state == Body::State::Failed) {
					Log::Issue(Log::Code::W117_ShapeMeasure, a_low + ": " + body->status);
				} else {
					Log::Info("Shape: " + a_low + " - " + body->status);
				}
			}
			if (a_user) {
				std::lock_guard l(g_bodyLock);
				body->users.insert(a_user);
			}
			return body;
		}

		float Round(float v, float step) { return std::round(v / step) * step; }

		BodyMesh::NodeAdapt RoundAdapt(BodyMesh::NodeAdapt n)
		{
			n.k = Round(n.k, 0.02f);
			n.shift = { Round(n.shift.x, 0.1f), Round(n.shift.y, 0.1f), Round(n.shift.z, 0.1f) };
			return n;
		}

		std::string AdaptText(const BodyMesh::NodeAdapt& n)
		{
			return std::format("{:.2f}/{:.1f},{:.1f},{:.1f}", n.k, n.shift.x, n.shift.y, n.shift.z);
		}

		// worker thread: how this body differs from the race's normal body, per bone
		CollisionAdapt ComputeAdapt(const std::string& a_key, const std::string& a_name, float a_weight, const std::map<std::string, float>& a_morphs,
			const Body& a_body, const Body& a_ref, const std::string& a_refFile, int a_mode, float a_minK, float a_maxK, float a_zt)
		{
			CollisionAdapt c;
			c.key = a_key;
			c.name = a_name;
			c.reference = a_refFile;
			static const std::map<std::string, float> kNone;
			const auto refSizes = BodyMesh::Measure(*a_ref.lowShape, a_ref.highShape, a_weight, nullptr, kNone, a_zt);
			const auto actSizes = BodyMesh::Measure(*a_body.lowShape, a_body.highShape, a_weight, a_body.morphs, a_morphs, a_zt);
			for (std::size_t z = 0; z < BodyMesh::kZoneCount; ++z) {
				if (refSizes.size[z] > 0.0f && actSizes.size[z] > 0.0f) {
					c.zoneK[z] = Round(std::clamp(actSizes.size[z] / refSizes.size[z], a_minK, a_maxK), 0.02f);
				}
			}
			if (a_mode >= 2) {
				const float weights[3] = { a_weight, 0.0f, 1.0f };
				std::map<std::string, BodyMesh::BoneFit> fa[3], fr[3];
				for (int i = 0; i < 3; ++i) {
					fa[i] = BodyMesh::FitBones(*a_body.lowShape, BodyMesh::Positions(*a_body.lowShape, a_body.highShape, weights[i], a_body.morphs, a_morphs));
					fr[i] = BodyMesh::FitBones(*a_ref.lowShape, BodyMesh::Positions(*a_ref.lowShape, a_ref.highShape, weights[i], nullptr, kNone));
				}
				for (auto& [bone, fit] : fa[0]) {
					auto r0 = fr[0].find(bone);
					if (r0 == fr[0].end()) {
						continue;
					}
					AdaptSet set;
					set.single = RoundAdapt(BodyMesh::Adapt(fit, r0->second, a_minK, a_maxK));
					auto pick = [&](int i) {
						auto a = fa[i].find(bone);
						auto r = fr[i].find(bone);
						return a != fa[i].end() && r != fr[i].end() ? RoundAdapt(BodyMesh::Adapt(a->second, r->second, a_minK, a_maxK)) : set.single;
					};
					set.w0 = pick(1);
					set.w100 = pick(2);
					c.nodes[bone] = set;
				}
			}
			std::string sig;
			for (auto& [bone, set] : c.nodes) {
				if (!set.single.Neutral() || !set.w0.Neutral() || !set.w100.Neutral()) {
					sig += bone + "=" + AdaptText(set.single) + ";" + AdaptText(set.w0) + ";" + AdaptText(set.w100) + " ";
				}
			}
			for (std::size_t z = 0; z < BodyMesh::kZoneCount; ++z) {
				if (std::fabs(c.zoneK[z] - 1.0f) > 0.005f) {
					sig += std::format("{}={:.2f} ", BodyMesh::ZoneName(static_cast<int>(z)), c.zoneK[z]);
				}
			}
			c.signature = sig;
			return c;
		}

		std::atomic<bool> g_collPending{ false };
		void ScheduleCollisionWrite(float a_delay)
		{
			if (!g_collPending.exchange(true)) {
				Scheduler::Schedule("shape:collision", a_delay, []() {
					g_collPending = false;
					Apply::Request(0.0f);
					if (Notify::Wants(Notify::Type::Collision, nullptr)) {
						Notify::SendGlobal(Notify::Type::Collision, std::format("NBCPP: body-fitted collision updated ({} character(s))", CollisionAdapts().size()));
					}
				});
			}
		}

		struct CollTest
		{
			std::string key, name;
			float k{ 1.0f };
		};
		std::mutex g_testLock;
		std::map<RE::FormID, CollTest> g_collTests;

		// ------------------------------------------------------------ actor state
		struct ActorState
		{
			ActorInfo info;
			CollisionAdapt coll;  // empty signature = neutral / off
			std::size_t signature{ 0 };
			Clock::time_point measured{};
			bool smpDirty{ false };
		};
		std::recursive_mutex g_stateLock;
		std::map<RE::FormID, ActorState> g_actors;
		std::map<RE::FormID, std::array<float, kZones>> g_population;  // sizes per actor (for auto thresholds)
		std::set<RE::FormID> g_suspended;
		std::atomic<int> g_cbpcApi{ -1 };
		std::atomic<bool> g_profilesChanged{ false };
		std::array<int, kZones> g_profileSteps{ 0, 0, 0, 0, 0 };  // steps the written profiles have (0 = none)
		std::atomic<bool> g_scanScheduled{ false };
		std::atomic<std::uint64_t> g_scanGen{ 0 };

		bool ZoneYielded(const Settings& a_s, int a_zone)
		{
			if (a_zone >= 0 && a_zone < kZones && Yield::RegionYielded(a_s.zones[static_cast<std::size_t>(a_zone)].region)) {
				return true;  // 1.8: another physics mod took this body part over
			}
			return a_zone <= kThighs && a_s.yieldToShapePhysics && ShapePhysicsPresent();
		}

		std::string ProfileName(int a_zone, int a_step)
		{
			return std::format("NBCPP_{}_{}", ZoneName(a_zone), a_step);
		}

		void CallCbpc(RE::Actor* a_actor, const std::string& a_profile, int a_percent)
		{
			RE::Actor* act = a_actor;
			auto args = RE::MakeFunctionArguments(std::move(act), RE::BSFixedString(a_profile), static_cast<std::int32_t>(a_percent));
			if (!Papyrus::Call("CBPCPluginScript", "ApplyBounceInterpolation", args, [](const RE::BSScript::Variable&) {})) {
				if (g_cbpcApi.exchange(0) != 0) {
					Log::Issue(Log::Code::W118_CbpcInterpolation,
						"CBPCPluginScript.ApplyBounceInterpolation not found - shape mode CBPC needs a CBPC version with bounce interpolation (SMP still works)");
				}
			} else {
				g_cbpcApi = 1;
			}
		}

		void RefreshCbpc(RE::Actor* a_actor)
		{
			RE::Actor* act = a_actor;
			auto args = RE::MakeFunctionArguments(std::move(act));
			Papyrus::Call("CBPCPluginScript", "RefreshActorBounceSettings", args, [](const RE::BSScript::Variable&) {});
		}

		// main thread: apply changed steps of one actor
		void ApplyActor(RE::Actor* a_actor, ActorState& a_st, bool a_force, bool a_stepsChanged = false)
		{
			const auto s = Get();
			bool cbpcChanged = false;
			bool smpChanged = false;
			const bool suspended = g_suspended.count(a_st.info.id) > 0;
			for (int z = 0; z < kZones; ++z) {
				const auto zi = static_cast<std::size_t>(z);
				const auto& c = s.zones[zi];
				a_st.info.yielded[zi] = ZoneYielded(s, z);
				const int want = (Config().enabled && s.enabled && c.enabled && !a_st.info.yielded[zi]) ? a_st.info.step[zi] : -1;
				// CBPC
				const bool cbpcOn = c.cbpc && want >= 0 && g_profileSteps[zi] == StepsFor(s, z) && g_cbpcApi != 0;
				const int cbpcWant = cbpcOn ? want : -1;
				if (!suspended && (cbpcWant != a_st.info.cbpcApplied[zi] || (a_force && cbpcWant >= 0))) {
					if (a_st.info.cbpcApplied[zi] >= 0 && a_st.info.cbpcApplied[zi] != cbpcWant) {
						CallCbpc(a_actor, ProfileName(z, a_st.info.cbpcApplied[zi]), 0);
					}
					if (cbpcWant >= 0) {
						CallCbpc(a_actor, ProfileName(z, cbpcWant), 100);
					}
					a_st.info.cbpcApplied[zi] = cbpcWant;
					cbpcChanged = true;
				}
				if (c.smp && (a_force || a_stepsChanged)) {
					smpChanged = true;
				}
			}
			if (cbpcChanged) {
				RefreshCbpc(a_actor);
			}
			if ((smpChanged || a_st.smpDirty) && SMP::Available()) {
				a_st.smpDirty = false;
				SMP::Schedule(a_st.info.key, 0.5f);
			}
		}

		struct Gathered
		{
			RE::FormID id{ 0 };
			std::string key, name, low, high, bodyKey;
			std::string refLow, refHigh, refKey;  // the race's normal body (reference for adaptive collision)
			float weight{ 0.5f };
			bool female{ false };
			float schlong{ -1.0f };
			std::map<std::string, float> morphs;
			std::size_t signature{ 0 };
		};

		RE::TESObjectARMA* BodyArma(RE::TESObjectARMO* a_armo, RE::TESRace* a_race)
		{
			if (!a_armo) {
				return nullptr;
			}
			RE::TESObjectARMA* fallback = nullptr;
			for (auto* aa : a_armo->armorAddons) {
				if (!aa || !aa->HasPartOf(RE::BGSBipedObjectForm::BipedObjectSlot::kBody)) {
					continue;
				}
				if (a_race && aa->IsValidRace(a_race)) {
					return aa;
				}
				if (!fallback) {
					fallback = aa;
				}
			}
			return fallback;
		}

		float SchlongLength(RE::Actor* a_actor)
		{
			auto root = a_actor->Get3D(false);
			if (!root) {
				return -1.0f;
			}
			static const char* names[] = { "NPC Genitals01 [Gen01]", "NPC Genitals02 [Gen02]", "NPC Genitals03 [Gen03]",
				"NPC Genitals04 [Gen04]", "NPC Genitals05 [Gen05]", "NPC Genitals06 [Gen06]" };
			float len = 0.0f;
			int found = 0;
			RE::NiAVObject* prev = nullptr;
			for (auto n : names) {
				auto node = root->GetObjectByName(RE::BSFixedString(n));
				if (!node) {
					break;
				}
				if (prev) {
					auto d = node->world.translate - prev->world.translate;
					len += std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
				}
				prev = node;
				++found;
			}
			const float scale = a_actor->GetScale();
			return found >= 3 && scale > 0.01f ? len / scale : -1.0f;
		}

		std::optional<Gathered> Gather(RE::Actor* a_actor, std::string& a_why)
		{
			auto base = a_actor ? a_actor->GetActorBase() : nullptr;
			if (!base || !a_actor->Is3DLoaded()) {
				a_why = "not loaded";
				return std::nullopt;
			}
			Gathered g;
			g.id = a_actor->GetFormID();
			g.key = Game::KeyFor(a_actor);
			g.name = Game::NameFor(a_actor);
			g.female = base->GetSex() == RE::SEX::kFemale;
			g.weight = std::clamp(base->weight / 100.0f, 0.0f, 1.0f);
			g.schlong = SchlongLength(a_actor);
			const auto s = Get();
			RE::TESObjectARMO* armo = nullptr;
			if (s.measureWorn) {
				armo = a_actor->GetWornArmor(RE::BGSBipedObjectForm::BipedObjectSlot::kBody);
			}
			if (!armo) {
				armo = base->skin;
			}
			if (!armo) {
				if (auto race = a_actor->GetRace()) {
					armo = race->skin;
				}
			}
			auto split = [&](RE::TESObjectARMA* aa, std::string& low, std::string& high) {
				const char* model = aa ? aa->bipedModels[g.female ? 1 : 0].GetModel() : nullptr;
				std::string path = model ? model : "";
				const auto lower = Util::Lower(path);
				if (lower.ends_with("_1.nif")) {
					high = path;
					low = path.substr(0, path.size() - 6) + "_0.nif";
				} else if (lower.ends_with("_0.nif")) {
					low = path;
					high = path.substr(0, path.size() - 6) + "_1.nif";
				} else {
					low = path;
				}
			};
			if (auto aa = BodyArma(armo, a_actor->GetRace())) {
				split(aa, g.low, g.high);
				g.bodyKey = Util::Lower(g.low);
			}
			if (auto race = a_actor->GetRace(); race && race->skin) {
				split(BodyArma(race->skin, race), g.refLow, g.refHigh);
			}
			if (g.refLow.empty()) {
				g.refLow = g.low;
				g.refHigh = g.high;
			}
			g.refKey = Util::Lower(g.refLow);
			if (g_skee) {
				MorphCollector mc;
				g_skee->VisitMorphValues(a_actor, mc);
				g.morphs = std::move(mc.values);
			}
			std::size_t h = std::hash<std::string>{}(g.bodyKey) ^ static_cast<std::size_t>(g.weight * 1000.0f);
			for (auto& [n, v] : g.morphs) {
				h = h * 1099511628211ull ^ std::hash<std::string>{}(n) ^ static_cast<std::size_t>(v * 10000.0f);
			}
			h ^= static_cast<std::size_t>(g.schlong * 100.0f) << 7;
			g.signature = h;
			return g;
		}

		void Finish(const Gathered& g, const BodyMesh::Sizes& a_sizes, const std::string& a_source, const std::string& a_note, const std::optional<CollisionAdapt>& a_coll)
		{
			auto actor = RE::TESForm::LookupByID<RE::Actor>(g.id);
			if (!actor || !actor->Is3DLoaded()) {
				return;
			}
			const auto s = Get();
			std::lock_guard l(g_stateLock);
			auto& st = g_actors[g.id];
			st.info.id = g.id;
			st.info.key = g.key;
			st.info.name = g.name;
			st.info.body = g.low;
			st.info.weight = g.weight * 100.0f;
			st.info.female = g.female;
			st.info.source = a_source;
			st.info.note = a_note;
			st.info.morphCount = static_cast<int>(g.morphs.size());
			st.signature = g.signature;
			st.measured = Clock::now();
			for (int z = 0; z < BodyMesh::kZoneCount; ++z) {
				st.info.size[static_cast<std::size_t>(z)] = a_sizes.size[static_cast<std::size_t>(z)];
			}
			st.info.size[kSchlong] = g.schlong;
			const auto oldSteps = st.info.step;
			auto& pop = g_population[g.id];
			pop = st.info.size;
			if (g_population.size() > 400) {
				g_population.erase(g_population.begin());
			}
			// emergency mapping
			std::array<float, kZones> fb{ -1, -1, -1, -1, -1 };
			bool useFb = false;
			if (auto it = s.fallback.find(Util::Lower(g.low)); it != s.fallback.end()) {
				fb = it->second;
				useFb = true;
			}
			for (int z = 0; z < kZones; ++z) {
				const auto zi = static_cast<std::size_t>(z);
				float t = -1.0f;
				if (useFb && fb[zi] >= 0.0f && (s.forceFallback || st.info.size[zi] < 0.0f)) {
					t = fb[zi];
				} else {
					auto [lo, hi] = Thresholds(s, z);
					t = TFor(st.info.size[zi], lo, hi);
				}
				st.info.t[zi] = t;
				const int n = StepsFor(s, z);
				if (t < 0.0f) {
					st.info.step[zi] = -1;
					continue;
				}
				const float exact = t * static_cast<float>(n);
				const int prev = st.info.step[zi];
				int next = static_cast<int>(std::lround(exact));
				if (prev >= 0 && prev <= n && std::fabs(exact - static_cast<float>(prev)) < 0.65f) {
					next = prev;  // hysteresis: no flip-flop around a border
				}
				st.info.step[zi] = std::clamp(next, 0, n);
			}
			ApplyActor(actor, st, false, oldSteps != st.info.step);
			if (oldSteps != st.info.step && s.enabled && Notify::Wants(Notify::Type::Shape, actor)) {
				std::string steps;
				for (int z = 0; z < kZones; ++z) {
					const auto zi = static_cast<std::size_t>(z);
					if (s.zones[zi].enabled && st.info.step[zi] >= 0 && st.info.step[zi] != oldSteps[zi]) {
						steps += std::format("{}{} {}/{}", steps.empty() ? "" : ", ", ZoneName(z), st.info.step[zi], StepsFor(s, z));
					}
				}
				if (!steps.empty()) {
					Notify::Send(Notify::Type::Shape, actor, std::format("NBCPP: {} - shape {}", g.name, steps));
				}
			}
			// adaptive collision: rewrite the collision files when this body's adapt changed
			const auto oldSig = st.coll.signature;
			st.coll = a_coll ? *a_coll : CollisionAdapt{};
			if (st.coll.signature != oldSig && AdaptiveCollisionActive()) {
				ScheduleCollisionWrite(s.collisionDelay);
			}
		}

		void MeasureActor(RE::Actor* a_actor, bool a_force)
		{
			std::string why;
			auto g = Gather(a_actor, why);
			if (!g) {
				return;
			}
			{
				std::lock_guard l(g_stateLock);
				if (auto it = g_actors.find(g->id); it != g_actors.end() && !a_force && it->second.signature == g->signature &&
					Clock::now() - it->second.measured < std::chrono::minutes(5)) {
					return;  // same body, weight and morphs
				}
			}
			const auto cfg = Get();
			const float zt = cfg.zoneThreshold;
			const int collMode = cfg.collisionMode;
			const float minK = cfg.collisionMinK, maxK = cfg.collisionMaxK;
			PostJob([g = std::move(*g), zt, collMode, minK, maxK]() {
				BodyMesh::Sizes sizes;
				std::string source = "fallback / none";
				std::string note;
				std::optional<CollisionAdapt> coll;
				if (!g.low.empty()) {
					auto body = GetBody(g.bodyKey, g.low, g.high, g.id);
					if (body->state == Body::State::Ready) {
						sizes = BodyMesh::Measure(*body->lowShape, body->highShape, g.weight, body->morphs, g.morphs, zt);
						source = std::format("mesh{}{}", body->highShape ? " + weight" : "", body->morphs && !g.morphs.empty() ? std::format(" + {} morphs", g.morphs.size()) : "");
						if (collMode > 0 && !g.refLow.empty()) {
							auto ref = g.refKey == g.bodyKey ? body : GetBody(g.refKey, g.refLow, g.refHigh, 0);
							if (ref->state == Body::State::Ready) {
								coll = ComputeAdapt(g.key, g.name, g.weight, g.morphs, *body, *ref, g.refLow, collMode, minK, maxK, zt);
							} else {
								note = "collision reference body: " + ref->status;
							}
						}
					} else {
						note = body->status;
					}
				} else {
					note = "no body mesh found (no skin / body armor addon)";
				}
				if (auto task = SKSE::GetTaskInterface()) {
					task->AddTask([g, sizes, source, note, coll]() {
						NBCPP_TRY_BEGIN
						Finish(g, sizes, source, note, coll);
						NBCPP_TRY_END("shape finish")
					});
				}
			});
		}

		void ScheduleScan(float a_delay)
		{
			const auto gen = g_scanGen.load();
			Scheduler::Schedule("shape:scan", a_delay, [gen]() {
				if (gen != g_scanGen) {
					return;
				}
				ScanNow();
				const auto s = Get();
				if (s.enabled) {
					ScheduleScan(s.scanSeconds);
				}
			});
		}

		class LoadSink : public RE::BSTEventSink<RE::TESObjectLoadedEvent>
		{
		public:
			static LoadSink* GetSingleton()
			{
				static LoadSink s;
				return &s;
			}
			RE::BSEventNotifyControl ProcessEvent(const RE::TESObjectLoadedEvent* a_event, RE::BSTEventSource<RE::TESObjectLoadedEvent>*) override
			{
				NBCPP_TRY_BEGIN
				if (a_event && a_event->loaded && Get().enabled) {
					const auto id = a_event->formID;
					Scheduler::Schedule(std::format("shape:{:08X}", id), 2.0f, [id]() {
						if (auto a = RE::TESForm::LookupByID<RE::Actor>(id)) {
							MeasureActor(a, false);
						}
					});
				}
				NBCPP_TRY_END("shape load event")
				return RE::BSEventNotifyControl::kContinue;
			}
		};

		// interpolation of one CBPC value set
		std::string ProfileText(int a_zone, int a_step, int a_steps, const AliasMap& a_small, const AliasMap& a_large)
		{
			const float t = a_steps > 0 ? static_cast<float>(a_step) / static_cast<float>(a_steps) : 0.0f;
			std::ostringstream o;
			o << "# " << kMarker << " - NBCPP shape profile, do not edit (menu: Shape)\n";
			o << "UniqueName = " << ProfileName(a_zone, a_step) << "\n\n";
			std::set<std::pair<std::string, std::string>> keys;
			for (auto& [a, ps] : a_small) {
				for (auto& [p, _] : ps) {
					keys.insert({ a, p });
				}
			}
			for (auto& [a, ps] : a_large) {
				for (auto& [p, _] : ps) {
					keys.insert({ a, p });
				}
			}
			auto& data = CbpcData::Get();
			for (auto& [alias, param] : keys) {
				if (Resolve::IsGenericParam(param) || alias.find_first_of(" \t") != std::string::npos) {
					continue;
				}
				auto pick = [&](const AliasMap& m) -> std::optional<Value> {
					if (auto ai = m.find(alias); ai != m.end()) {
						if (auto pi = ai->second.find(param); pi != ai->second.end()) {
							return pi->second;
						}
					}
					if (auto b = data.BaseValue(alias, param)) {
						return b;
					}
					if (auto d = Resolve::KnownDefault(param)) {
						return Value{ *d, *d };
					}
					return std::nullopt;
				};
				auto a = pick(a_small), b = pick(a_large);
				if (!a || !b) {
					continue;
				}
				const float v100 = a->w100 + (b->w100 - a->w100) * t;
				const float v0 = a->w0 + (b->w0 - a->w0) * t;
				if (!std::isfinite(v100) || !std::isfinite(v0)) {
					continue;
				}
				o << std::format("{}.{} {:.6f} {:.6f}\n", alias, param, v100, v0);
			}
			return o.str();
		}
	}

	// ================================================================ public

	Settings Get()
	{
		std::lock_guard l(g_cfgLock);
		return g_cfg;
	}

	void Set(const Settings& a_settings)
	{
		bool wasEnabled = false;
		const bool collWas = AdaptiveCollisionActive();
		const int modeWas = Get().collisionMode;
		{
			std::lock_guard l(g_cfgLock);
			wasEnabled = g_cfg.enabled;
			g_cfg = a_settings;
			g_cfg.steps = std::clamp(g_cfg.steps, 1, 50);
		}
		Scheduler::Schedule("shape:save", 1.0f, []() { SaveNow(); });
		Reevaluate();
		if (collWas != AdaptiveCollisionActive() || modeWas != a_settings.collisionMode) {
			ScheduleCollisionWrite(3.0f);  // add / remove the adapted collision files
		}
		if (a_settings.enabled && !wasEnabled) {
			++g_scanGen;
			ScheduleScan(1.0f);
		}
	}

	void Reevaluate()
	{
		// re-evaluate every known actor with the new thresholds / presets / global state
		Scheduler::Schedule("shape:reeval", 1.0f, []() {
			std::vector<RE::FormID> ids;
			{
				std::lock_guard l(g_stateLock);
				for (auto& [id, st] : g_actors) {
					ids.push_back(id);
					st.smpDirty = true;
				}
			}
			for (auto id : ids) {
				if (auto a = RE::TESForm::LookupByID<RE::Actor>(id)) {
					MeasureActor(a, true);
				}
			}
		});
	}

	Range Population(int a_zone)
	{
		Range r;
		if (a_zone < 0 || a_zone >= kZones) {
			return r;
		}
		std::vector<float> v;
		{
			std::lock_guard l(g_stateLock);
			for (auto& [_, sizes] : g_population) {
				if (sizes[static_cast<std::size_t>(a_zone)] > 0.0f) {
					v.push_back(sizes[static_cast<std::size_t>(a_zone)]);
				}
			}
		}
		r.count = static_cast<int>(v.size());
		if (v.empty()) {
			return r;
		}
		std::sort(v.begin(), v.end());
		auto at = [&](float f) { return v[static_cast<std::size_t>(f * static_cast<float>(v.size() - 1) + 0.5f)]; };
		r.lo = at(0.1f);
		r.hi = at(0.9f);
		return r;
	}

	std::pair<float, float> Thresholds(const Settings& a_s, int a_zone)
	{
		const auto& c = a_s.zones[static_cast<std::size_t>(a_zone)];
		if (!c.autoThresholds && c.largeAt > c.smallAt) {
			return { c.smallAt, c.largeAt };
		}
		auto pop = Population(a_zone);
		if (pop.count >= 5 && pop.hi > pop.lo) {
			return { pop.lo, pop.hi };
		}
		if (pop.count > 0) {
			const float mid = (pop.lo + pop.hi) * 0.5f;
			return { mid * 0.85f, mid * 1.15f };
		}
		return { c.smallAt, c.largeAt };
	}

	std::vector<ActorInfo> Actors()
	{
		std::lock_guard l(g_stateLock);
		std::vector<ActorInfo> out;
		for (auto& [_, st] : g_actors) {
			out.push_back(st.info);
		}
		return out;
	}

	std::optional<ActorInfo> InfoFor(RE::FormID a_id)
	{
		std::lock_guard l(g_stateLock);
		if (auto it = g_actors.find(a_id); it != g_actors.end()) {
			return it->second.info;
		}
		return std::nullopt;
	}

	std::vector<BodyInfo> Bodies()
	{
		std::lock_guard l(g_bodyLock);
		std::vector<BodyInfo> out;
		for (auto& [file, b] : g_bodies) {
			out.push_back({ file, b->state == Body::State::Loading ? "loading..." : b->status, static_cast<int>(b->users.size()) });
		}
		return out;
	}

	void Init()
	{
		NBCPP_TRY_BEGIN
		{
			std::lock_guard l(g_cfgLock);
			g_cfg = FromIni(kShapeIni);
		}
		if (auto holder = RE::ScriptEventSourceHolder::GetSingleton()) {
			holder->AddEventSink<RE::TESObjectLoadedEvent>(LoadSink::GetSingleton());
		}
		WriteProfiles();
		NBCPP_TRY_END("Shape::Init")
	}

	void ReloadSettings()
	{
		NBCPP_TRY_BEGIN
		Set(FromIni(kShapeIni));
		NBCPP_TRY_END("Shape::ReloadSettings")
	}

	void OnPostLoad()
	{
		NBCPP_TRY_BEGIN
		SKEE::InterfaceExchangeMessage msg;
		if (auto m = SKSE::GetMessagingInterface()) {
			m->Dispatch(SKEE::InterfaceExchangeMessage::kExchangeInterface, &msg, sizeof(SKEE::InterfaceExchangeMessage*), "SKEE");
		}
		if (msg.interfaceMap) {
			auto i = static_cast<SKEE::IBodyMorphInterface*>(msg.interfaceMap->QueryInterface("BodyMorph"));
			const auto v = i ? i->GetVersion() : 0u;
			if (i && v >= 1 && v < 100) {
				g_skee = i;
				Log::Info(std::format("Shape: RaceMenu body morph interface v{} found", v));
			} else {
				Log::Issue(Log::Code::W119_Skee, std::format("RaceMenu body morph interface missing or unexpected (version {}) - shape mode measures without morphs", v));
			}
		} else {
			Log::Info("Shape: RaceMenu (SKEE) not found - morphs are not counted (meshes and weight still are)");
		}
		NBCPP_TRY_END("Shape::OnPostLoad")
	}

	void OnGameLoaded()
	{
		{
			std::lock_guard l(g_stateLock);
			g_actors.clear();  // CBPC interpolation state does not survive a load
			g_suspended.clear();
		}
		++g_scanGen;
		if (Get().enabled) {
			ScheduleScan(5.0f);
		}
	}

	void MeasureNow(RE::Actor* a_actor)
	{
		NBCPP_TRY_BEGIN
		MeasureActor(a_actor, true);
		NBCPP_TRY_END("Shape::MeasureNow")
	}

	void ScanNow()
	{
		NBCPP_TRY_BEGIN
		const auto s = Get();
		auto player = RE::PlayerCharacter::GetSingleton();
		if (!s.enabled || !player) {
			return;
		}
		if (s.player) {
			MeasureActor(player, false);
		}
		if (!s.npcs) {
			return;
		}
		auto lists = RE::ProcessLists::GetSingleton();
		if (!lists) {
			return;
		}
		const auto ppos = player->GetPosition();
		std::vector<std::pair<float, RE::Actor*>> nearby;
		for (auto& h : lists->highActorHandles) {
			auto a = h.get().get();
			if (!a || a == player || !a->Is3DLoaded() || a->IsDead()) {
				continue;
			}
			const float d = a->GetPosition().GetDistance(ppos);
			if (d <= s.radius) {
				nearby.push_back({ d, a });
			}
		}
		std::sort(nearby.begin(), nearby.end(), [](auto& x, auto& y) { return x.first < y.first; });
		for (std::size_t i = 0; i < nearby.size() && static_cast<int>(i) < s.maxActors; ++i) {
			MeasureActor(nearby[i].second, false);
		}
		NBCPP_TRY_END("Shape::ScanNow")
	}

	std::string WriteProfiles()
	{
		std::string status;
		NBCPP_TRY_BEGIN
		const auto s = Get();
		std::set<std::string> keep;
		int written = 0, changed = 0;
		auto& store = Store::Get();
		std::lock_guard g(store.lock);
		auto& lib = PresetLibrary::Get();
		auto& data = CbpcData::Get();
		auto baseLookup = [&](const std::string& alias, const std::string& param) { return data.BaseValue(alias, param); };
		auto baseParams = [&](const std::string& alias) { return data.BaseParams(alias); };
		for (int z = 0; z < kZones; ++z) {
			const auto zi = static_cast<std::size_t>(z);
			g_profileSteps[zi] = 0;
			const auto& c = s.zones[zi];
			if (!s.enabled || !c.enabled || !c.cbpc) {
				continue;
			}
			const auto* small = lib.Find(c.region, c.small);
			const auto* large = lib.Find(c.region, c.large);
			if (!small || !large) {
				Log::Issue(Log::Code::W117_ShapeMeasure, std::format("Shape {}: choose a small and a large {} preset (CBPC profiles not written)", ZoneName(z), c.region));
				continue;
			}
			auto aliases = data.AliasesForRegion(c.region);
			auto rs = Resolve::ResolveCbpc(small->cbpc, small->simple, aliases, baseLookup, baseParams);
			auto rl = Resolve::ResolveCbpc(large->cbpc, large->simple, aliases, baseLookup, baseParams);
			if (rs.values.empty() && rl.values.empty()) {
				continue;  // SMP-only presets
			}
			const int n = StepsFor(s, z);
			bool ok = true;
			for (int i = 0; i <= n; ++i) {
				const auto fname = std::format("CBPCBounceinterpolationconfig_NBCPP_{}_{}.txt", ZoneName(z), i);
				const auto path = kPluginDir / fname;
				keep.insert(Util::Lower(fname));
				const auto text = ProfileText(z, i, n, rs.values, rl.values);
				std::string cur;
				if (Util::ReadText(path, cur) && cur == text) {
					++written;
					continue;
				}
				std::string err;
				if (!Util::IsOursOrMissing(path, kMarker) || !Util::WriteTextAtomic(path, text, err)) {
					Log::Issue(Log::Code::E023_ShapeFiles, fname + " not written " + err);
					ok = false;
					break;
				}
				++written;
				++changed;
			}
			if (ok) {
				g_profileSteps[zi] = n;
			}
		}
		// remove profiles NBCPP no longer needs
		int removed = 0;
		std::error_code ec;
		std::vector<std::filesystem::path> stale;
		for (std::filesystem::directory_iterator it(kPluginDir, ec), end; !ec && it != end; it.increment(ec)) {
			const auto lower = Util::Lower(it->path().filename().string());
			if (lower.starts_with(kProfilePrefix) && !lower.starts_with("cbpcbounceinterpolationconfig_nbcpp_scene_") && lower.ends_with(".txt") && !keep.count(lower) &&
				Util::ReadFirstLine(it->path()).find(kMarker) != std::string::npos) {
				stale.push_back(it->path());
			}
		}
		for (auto& p : stale) {
			std::error_code rec;
			if (std::filesystem::remove(p, rec)) {
				++removed;
			}
		}
		if (changed > 0) {
			g_profilesChanged = true;
		}
		status = std::format("Shape CBPC profiles: {} ready, {} new/changed, {} removed.{}", written, changed, removed,
			changed > 0 ? " Restart the game once so CBPC reads the new profiles." : "");
		Log::Info(status);
		NBCPP_TRY_END("Shape::WriteProfiles")
		return status;
	}

	bool ProfilesNeedRestart()
	{
		return g_profilesChanged;
	}

	SmpTuning LerpSmp(const SmpTuning& a, const SmpTuning& b, float t)
	{
		t = std::clamp(t, 0.0f, 1.0f);
		SmpTuning o;
		auto L = [t](float x, float y) { return x + (y - x) * t; };
		o.mult.weight = L(a.mult.weight, b.mult.weight);
		o.mult.gravity = L(a.mult.gravity, b.mult.gravity);
		o.mult.damping = L(a.mult.damping, b.mult.damping);
		o.mult.stiffness = L(a.mult.stiffness, b.mult.stiffness);
		o.mult.range = L(a.mult.range, b.mult.range);
		o.mult.frozen = t < 0.5f ? a.mult.frozen : b.mult.frozen;
		std::set<std::pair<std::string, std::string>> keys;
		for (auto& [sel, ps] : a.bones) {
			for (auto& [p, _] : ps) {
				keys.insert({ sel, p });
			}
		}
		for (auto& [sel, ps] : b.bones) {
			for (auto& [p, _] : ps) {
				keys.insert({ sel, p });
			}
		}
		for (auto& [sel, p] : keys) {
			const Entry* ea = nullptr;
			const Entry* eb = nullptr;
			if (auto i = a.bones.find(sel); i != a.bones.end()) {
				if (auto j = i->second.find(p); j != i->second.end()) {
					ea = &j->second;
				}
			}
			if (auto i = b.bones.find(sel); i != b.bones.end()) {
				if (auto j = i->second.find(p); j != i->second.end()) {
					eb = &j->second;
				}
			}
			Entry e;
			if (ea && eb && ea->w100.mode == eb->w100.mode) {
				e.w100 = { ea->w100.mode, L(ea->w100.v, eb->w100.v) };
				e.w0 = { ea->w0.mode, L(ea->w0.v, eb->w0.v) };
			} else if (ea && eb) {
				e = t < 0.5f ? *ea : *eb;
			} else if (ea || eb) {
				// only one side sets it: fade a factor towards x1, keep absolute values of the nearer side
				const Entry& only = ea ? *ea : *eb;
				const float weightOfSide = ea ? 1.0f - t : t;
				if (only.w100.mode == Mode::Factor) {
					e.w100 = { Mode::Factor, 1.0f + (only.w100.v - 1.0f) * weightOfSide };
					e.w0 = { Mode::Factor, 1.0f + (only.w0.v - 1.0f) * weightOfSide };
				} else if (only.w100.mode == Mode::Relative) {
					e.w100 = { Mode::Relative, only.w100.v * weightOfSide };
					e.w0 = { Mode::Relative, only.w0.v * weightOfSide };
				} else if (weightOfSide >= 0.5f) {
					e = only;
				} else {
					continue;
				}
			}
			o.bones[sel][p] = e;
		}
		return o;
	}

	void AdjustSmp(RE::Actor* a_actor, std::map<std::string, SmpTuning>& a_params)
	{
		if (!a_actor) {
			return;
		}
		const auto s = Get();
		if (!s.enabled) {
			return;
		}
		std::array<int, kZones> steps{};
		{
			std::lock_guard l(g_stateLock);
			auto it = g_actors.find(a_actor->GetFormID());
			if (it == g_actors.end()) {
				return;
			}
			steps = it->second.info.step;
		}
		auto& lib = PresetLibrary::Get();
		for (int z = 0; z < kZones; ++z) {
			const auto zi = static_cast<std::size_t>(z);
			const auto& c = s.zones[zi];
			if (!c.enabled || !c.smp || steps[zi] < 0 || ZoneYielded(s, z)) {
				continue;
			}
			const auto* small = lib.Find(c.region, c.small);
			const auto* large = lib.Find(c.region, c.large);
			if (!small || !large) {
				continue;
			}
			const float t = static_cast<float>(steps[zi]) / static_cast<float>(StepsFor(s, z));
			auto tuned = LerpSmp(small->Smp(), large->Smp(), t);
			if (tuned.IsNeutral()) {
				a_params.erase(c.region);
			} else {
				a_params[c.region] = std::move(tuned);
			}
		}
	}

	void SuspendCbpc(RE::FormID a_id, bool a_suspend)
	{
		std::lock_guard l(g_stateLock);
		if (a_suspend) {
			g_suspended.insert(a_id);
			if (auto it = g_actors.find(a_id); it != g_actors.end()) {
				auto actor = RE::TESForm::LookupByID<RE::Actor>(a_id);
				for (int z = 0; z < kZones && actor; ++z) {
					auto& applied = it->second.info.cbpcApplied[static_cast<std::size_t>(z)];
					if (applied >= 0) {
						CallCbpc(actor, ProfileName(z, applied), 0);
						applied = -1;
					}
				}
				if (actor) {
					RefreshCbpc(actor);
				}
			}
		} else {
			g_suspended.erase(a_id);
			if (auto it = g_actors.find(a_id); it != g_actors.end()) {
				if (auto actor = RE::TESForm::LookupByID<RE::Actor>(a_id)) {
					ApplyActor(actor, it->second, true);
				}
			}
		}
	}

	bool AdaptiveCollisionActive()
	{
		const auto s = Get();
		return Config().enabled && Config().collisionEnabled && s.enabled && s.collisionMode > 0;
	}

	std::vector<CollisionAdapt> CollisionAdapts()
	{
		std::vector<CollisionAdapt> out;
		std::map<RE::FormID, CollTest> tests;
		{
			std::lock_guard l(g_testLock);
			tests = g_collTests;
		}
		const bool active = AdaptiveCollisionActive();
		std::lock_guard l(g_stateLock);
		if (active) {
			// the most recently measured characters only (keeps the number of collision files small)
			std::vector<const ActorState*> list;
			for (auto& [id, st] : g_actors) {
				if (!st.coll.signature.empty() && !tests.count(id)) {
					list.push_back(&st);
				}
			}
			std::sort(list.begin(), list.end(), [](auto* a, auto* b) {
				if ((a->info.key == "Player") != (b->info.key == "Player")) {
					return a->info.key == "Player";
				}
				return a->measured > b->measured;
			});
			const std::size_t cap = static_cast<std::size_t>(std::max(Get().maxActors * 2, 20));
			for (std::size_t i = 0; i < list.size() && i < cap; ++i) {
				out.push_back(list[i]->coll);
			}
		}
		for (auto& [id, t] : tests) {
			CollisionAdapt c;
			c.key = t.key;
			c.name = t.name;
			c.testK = t.k;
			c.signature = std::format("test {:.2f}", t.k);
			out.push_back(std::move(c));
		}
		return out;
	}

	std::optional<CollisionAdapt> CollisionAdaptFor(RE::FormID a_id)
	{
		std::lock_guard l(g_stateLock);
		if (auto it = g_actors.find(a_id); it != g_actors.end()) {
			return it->second.coll;
		}
		return std::nullopt;
	}

	void TransformSphere(const CollisionAdapt& a_adapt, const std::string& a_node, int a_group, int a_groups, float& x, float& y, float& z, float& r)
	{
		if (a_adapt.testK >= 0.0f) {
			r *= a_adapt.testK;
			return;
		}
		const auto node = Util::Lower(a_node);
		if (auto it = a_adapt.nodes.find(node); it != a_adapt.nodes.end()) {
			// "weight 0 | weight 100" lines use the matching body; single lines the character's own weight
			const auto& n = a_groups == 2 ? (a_group == 0 ? it->second.w0 : it->second.w100) : it->second.single;
			x = x * n.k + n.shift.x;
			y = y * n.k + n.shift.y;
			z = z * n.k + n.shift.z;
			r *= n.k;
			return;
		}
		const int zone = BodyMesh::ZoneOfBone(node);
		if (zone >= 0) {
			const float k = a_adapt.zoneK[static_cast<std::size_t>(zone)];
			x *= k;
			y *= k;
			z *= k;
			r *= k;
		}
	}

	std::string CollisionTest(RE::Actor* a_actor, float a_k, float a_seconds)
	{
		if (!a_actor) {
			return "No character.";
		}
		if (!Config().collisionEnabled) {
			return "Collision presets are off in settings - turn them on first.";
		}
		const auto id = a_actor->GetFormID();
		{
			std::lock_guard l(g_testLock);
			g_collTests[id] = { Game::KeyFor(a_actor), Game::NameFor(a_actor), a_k };
		}
		Apply::Request(0.0f);
		Scheduler::Schedule(std::format("shape:colltest:{:08X}", id), a_seconds, [id]() {
			{
				std::lock_guard l(g_testLock);
				g_collTests.erase(id);
			}
			Apply::Request(0.0f);
		});
		return std::format("Collision x{:.1f} on {} for {:.0f} s (CBPC reloads twice: now and after the test).", a_k, Game::NameFor(a_actor), a_seconds);
	}

	std::string PreviewExtreme(RE::Actor* a_actor, bool a_large, float a_seconds)
	{
		if (!a_actor) {
			return "No character.";
		}
		const auto s = Get();
		const auto id = a_actor->GetFormID();
		std::vector<std::pair<int, int>> shown;  // zone, step
		{
			std::lock_guard l(g_stateLock);
			g_suspended.insert(id);
			std::array<int, kZones> applied{ -1, -1, -1, -1, -1 };
			if (auto it = g_actors.find(id); it != g_actors.end()) {
				applied = it->second.info.cbpcApplied;
				it->second.info.cbpcApplied = { -1, -1, -1, -1, -1 };
			}
			for (int z = 0; z < kZones; ++z) {
				const auto zi = static_cast<std::size_t>(z);
				const int n = g_profileSteps[zi];
				if (applied[zi] >= 0) {
					CallCbpc(a_actor, ProfileName(z, applied[zi]), 0);
				}
				if (n > 0 && s.zones[zi].enabled) {
					const int step = a_large ? n : 0;
					CallCbpc(a_actor, ProfileName(z, step), 100);
					shown.push_back({ z, step });
				}
			}
		}
		RefreshCbpc(a_actor);
		if (shown.empty()) {
			std::lock_guard l(g_stateLock);
			g_suspended.erase(id);
			return "No CBPC shape profiles yet: choose small + large presets, write the profiles and restart once.";
		}
		Scheduler::Schedule(std::format("shape:preview:{:08X}", id), a_seconds, [id, shown]() {
			auto a = RE::TESForm::LookupByID<RE::Actor>(id);
			if (!a) {
				return;
			}
			for (auto& [z, step] : shown) {
				CallCbpc(a, ProfileName(z, step), 0);
			}
			SuspendCbpc(id, false);  // back to its own steps
		});
		return std::format("{} preset on {} for {:.0f} s ({} zone(s)). If nothing changes: CBPC has not loaded the profiles yet (restart).",
			a_large ? "Large" : "Small", Game::NameFor(a_actor), a_seconds, shown.size());
	}

	void ClearBodyCache()
	{
		{
			std::lock_guard l(g_bodyLock);
			g_bodies.clear();
		}
		Reevaluate();
	}

	bool SkeeAvailable()
	{
		return g_skee != nullptr;
	}

	int CbpcApiState()
	{
		return g_cbpcApi;
	}

	bool ShapePhysicsPresent()
	{
		auto dh = RE::TESDataHandler::GetSingleton();
		return dh && GT::PluginActive("ShapePhysicsUnified.esp");
	}

	std::string Status()
	{
		const auto s = Get();
		if (!s.enabled) {
			return "Shape mode is off.";
		}
		int zones = 0;
		for (auto& z : s.zones) {
			zones += z.enabled ? 1 : 0;
		}
		std::size_t actors = 0;
		{
			std::lock_guard l(g_stateLock);
			actors = g_actors.size();
		}
		return std::format("Shape mode on: {} zone(s), {} character(s) measured. Morphs: {}. CBPC per character: {}.{}", zones, actors,
			g_skee ? "RaceMenu" : "not available", g_cbpcApi == 1 ? "works" : g_cbpcApi == 0 ? "NOT available (old CBPC)" : "not used yet",
			ShapePhysicsPresent() && s.yieldToShapePhysics ? " Shape Physics mod found: its zones are left to it." : "");
	}
}
