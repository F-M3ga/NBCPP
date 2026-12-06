#pragma once

// Windows headers (rpcndr.h) #define small as char - it breaks normal names like "small".
#ifdef small
#	undef small
#endif

#include "BodyMesh.h"
#include "Types.h"

// Shape mode: measures each character's body (the .nif it really wears + RaceMenu morphs + weight, so it works
// with OBody, Body Change, AutoBody, fixed BodySlide builds ...) and blends per zone between YOUR "small" and
// "large" preset. CBPC per character through CBPC's bounce interpolation (no global reload, no twitch),
// SMP through NBCPP's per-character SMP copies. Fully optional: off by default, nothing happens until enabled.

namespace NBCPP::Shape
{
	enum : int { kBreasts = 0, kButt, kBelly, kThighs, kSchlong, kZones };
	const char* ZoneName(int a_zone);
	const char* DefaultRegion(int a_zone);

	struct ZoneCfg
	{
		bool enabled{ false };
		std::string region;            // NBCPP region whose presets are blended
		std::string small, large;      // preset names in that region
		bool autoThresholds{ true };   // from the characters measured so far (10 % / 90 %)
		float smallAt{ 0.0f };         // size where "small" is reached (game units)
		float largeAt{ 0.0f };         // size where "large" is reached
		int steps{ 0 };                // 0 = use the global step count
		bool cbpc{ true };
		bool smp{ true };
	};

	struct Settings
	{
		bool enabled{ false };
		int steps{ 10 };               // 1..50 levels between small and large
		bool player{ true };
		bool npcs{ true };
		float radius{ 3000.0f };
		int maxActors{ 20 };
		float scanSeconds{ 5.0f };
		bool yieldToShapePhysics{ true };  // leave breasts/butt/belly/thighs to the Shape Physics mod when installed
		bool measureWorn{ false };     // measure the worn body-slot item instead of the body skin
		float zoneThreshold{ 0.3f };   // bone weight needed for a vertex to count for a zone
		std::array<ZoneCfg, kZones> zones;
		// emergency mapping: body file (lower case) -> per zone value 0..1 (-1 = measure)
		std::map<std::string, std::array<float, kZones>> fallback;
		bool forceFallback{ false };   // use the mapping even when measuring works
		// adaptive collision: CBPC collision spheres follow each body (0 off, 1 size only, 2 fit to the mesh)
		int collisionMode{ 2 };
		float collisionMinK{ 0.6f };   // smallest / largest sphere scale
		float collisionMaxK{ 1.8f };
		float collisionDelay{ 15.0f }; // seconds between collision rewrites (each rewrite reloads CBPC)
	};

	Settings Get();
	void Set(const Settings& a_settings);  // saves NBCPP/Shape.ini (debounced) and re-evaluates
	void Reevaluate();                     // re-apply every known character (e.g. after NBCPP on/off)
	int StepsFor(const Settings& a_s, int a_zone);

	struct ActorInfo
	{
		RE::FormID id{ 0 };
		std::string key, name;
		std::string body;    // body file measured
		std::string source;  // "mesh + 12 morphs", "fallback", ...
		std::string note;    // last problem
		float weight{ 0.0f };
		bool female{ false };
		std::array<float, kZones> size{ -1, -1, -1, -1, -1 };
		std::array<float, kZones> t{ -1, -1, -1, -1, -1 };
		std::array<int, kZones> step{ -1, -1, -1, -1, -1 };
		std::array<int, kZones> cbpcApplied{ -1, -1, -1, -1, -1 };
		std::array<bool, kZones> yielded{};
		int morphCount{ 0 };
	};
	std::vector<ActorInfo> Actors();
	std::optional<ActorInfo> InfoFor(RE::FormID a_id);

	struct Range
	{
		float lo{ 0 }, hi{ 0 };
		int count{ 0 };
	};
	Range Population(int a_zone);              // 10 % / 90 % of the sizes measured so far
	std::pair<float, float> Thresholds(const Settings& a_s, int a_zone);  // effective small / large size

	struct BodyInfo
	{
		std::string file;
		std::string status;  // "ok 13554 verts, tri 87 morphs" / error
		int users{ 0 };
	};
	std::vector<BodyInfo> Bodies();

	// lifecycle
	void Init();          // data loaded
	void ReloadSettings();  // Shape.ini again (after a restore)
	void OnPostLoad();    // SKSE post load: RaceMenu morph interface
	void OnGameLoaded();

	void MeasureNow(RE::Actor* a_actor);  // main thread
	void ScanNow();                       // main thread
	std::string WriteProfiles();          // CBPC interpolation profiles from the small/large presets
	bool ProfilesNeedRestart();           // profiles were created / changed this session

	// called by SMP while building an actor's SMP tuning (store lock held)
	void AdjustSmp(RE::Actor* a_actor, std::map<std::string, SmpTuning>& a_params);
	SmpTuning LerpSmp(const SmpTuning& a_small, const SmpTuning& a_large, float a_t);
	float TFor(float a_size, float a_smallAt, float a_largeAt);

	// ---- adaptive collision ----
	struct AdaptSet
	{
		BodyMesh::NodeAdapt single, w0, w100;  // actor weight / 0 weight / 100 weight
	};
	struct CollisionAdapt
	{
		std::string key, name;
		std::map<std::string, AdaptSet> nodes;   // lower case bone name -> adapt (fit mode)
		std::array<float, BodyMesh::kZoneCount> zoneK{ 1, 1, 1, 1 };  // size mode / fallback per zone
		std::string reference;                  // reference body file
		std::string signature;                  // rounded values (same signature = same file)
		float testK{ -1.0f };                   // self-test override (radius factor), < 0 = none
	};
	bool AdaptiveCollisionActive();
	std::vector<CollisionAdapt> CollisionAdapts();                 // characters with a non-neutral adapt (or a test)
	std::optional<CollisionAdapt> CollisionAdaptFor(RE::FormID a_id);
	// p, r of one collision sphere of a_node; a_group / a_groups = weight group of the line ("a | b": 0 = weight 0, 1 = weight 100)
	void TransformSphere(const CollisionAdapt& a_adapt, const std::string& a_node, int a_group, int a_groups, float& x, float& y, float& z, float& r);
	// self-test: radius factor for one character for a few seconds (0 = collision off, 1.6 = big)
	std::string CollisionTest(RE::Actor* a_actor, float a_k, float a_seconds);
	// preview: put step 0 (small) or the last step (large) on a character for a few seconds
	std::string PreviewExtreme(RE::Actor* a_actor, bool a_large, float a_seconds);
	void ClearBodyCache();

	// scenes: while suspended NBCPP does not touch this actor's CBPC shape profiles
	void SuspendCbpc(RE::FormID a_id, bool a_suspend);

	// status
	bool SkeeAvailable();
	int CbpcApiState();  // -1 unknown, 0 missing, 1 works
	bool ShapePhysicsPresent();
	std::string Status();
}
