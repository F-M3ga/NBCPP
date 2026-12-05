#pragma once

// Pure body-mesh reading and measuring (no game dependency, unit testable).
// Reads Skyrim SE .nif (BSTriShape + NiSkinPartition, version 20.2.0.7 / bsver 100) and BodySlide .tri files,
// and measures body zones (breasts, butt, belly, thighs) from vertices + bone weights.
// Every read is bounds checked: a broken file gives an error text, never a crash.

namespace NBCPP::BodyMesh
{
	struct Vec3
	{
		float x{ 0 }, y{ 0 }, z{ 0 };
	};

	enum Zone : int { kBreasts = 0, kButt, kBelly, kThighs, kZoneCount };
	const char* ZoneName(int a_zone);

	// skin space -> bone space (NiSkinData bone transform): v' = t + s * (R * v)
	struct Xf
	{
		std::array<float, 9> r{ 1, 0, 0, 0, 1, 0, 0, 0, 1 };  // row major
		Vec3 t{};
		float s{ 1.0f };
		bool valid{ false };
		Vec3 Apply(const Vec3& a_v) const
		{
			return { t.x + s * (r[0] * a_v.x + r[1] * a_v.y + r[2] * a_v.z),
				t.y + s * (r[3] * a_v.x + r[4] * a_v.y + r[5] * a_v.z),
				t.z + s * (r[6] * a_v.x + r[7] * a_v.y + r[8] * a_v.z) };
		}
	};

	// up to 4 strongest bone influences of a vertex (index into Shape::bones)
	struct VertexBones
	{
		std::array<std::uint16_t, 4> bone{ 0, 0, 0, 0 };
		std::array<float, 4> w{ 0, 0, 0, 0 };
	};

	// One skinned shape of a nif.
	struct Shape
	{
		std::string name;
		std::vector<Vec3> verts;
		// per vertex: summed bone weight per zone (0..1)
		std::vector<std::array<float, kZoneCount>> zoneWeight;
		std::vector<std::string> bones;  // bone names of the skin
		std::vector<Xf> boneXf;          // per bone (same order as bones), from NiSkinData
		std::vector<VertexBones> vertexBones;
	};

	struct Nif
	{
		std::vector<Shape> shapes;
		std::string bodyTri;  // NiStringExtraData "BODYTRI" (path below meshes\), may be empty
		std::string error;
	};

	// Which zone a bone belongs to (-1 = none). Works for CBBE/3BA ("NPC L Breast", "L Breast01", "NPC Belly",
	// "NPC L Butt", "NPC L FrontThigh") and GT Softbody ("L Breast00", "Soft_L101", "NPC L RearThigh").
	int ZoneOfBone(const std::string& a_bone);

	Nif ReadNif(const std::vector<std::uint8_t>& a_bytes);

	// BodySlide TRI: shape name -> morph name (lower case) -> sparse offsets (vertex index, offset)
	struct Morph
	{
		std::vector<std::pair<std::uint32_t, Vec3>> offsets;
	};
	struct Tri
	{
		std::map<std::string, std::map<std::string, Morph>> shapes;
		std::string error;
	};
	Tri ReadTri(const std::vector<std::uint8_t>& a_bytes);

	// Measured size per zone in game units (cube root of the 10-90 % extents; average of left and right).
	// < 0 = zone not present in the mesh.
	struct Sizes
	{
		std::array<float, kZoneCount> size{ -1, -1, -1, -1 };
		std::array<int, kZoneCount> verts{ 0, 0, 0, 0 };
	};

	// Picks the body shape (most vertices with zone weights).
	const Shape* BodyShape(const Nif& a_nif);

	// weight 0..1 blends _0 (low) and _1 (high); morphs: lower-case name -> value (RaceMenu morph values).
	Sizes Measure(const Shape& a_low, const Shape* a_high, float a_weight, const std::map<std::string, Morph>* a_morphs,
		const std::map<std::string, float>& a_morphValues, float a_zoneThreshold = 0.3f);

	// Final vertex positions: _0/_1 blended by weight (0..1) plus RaceMenu morphs.
	std::vector<Vec3> Positions(const Shape& a_low, const Shape* a_high, float a_weight, const std::map<std::string, Morph>* a_morphs,
		const std::map<std::string, float>& a_morphValues);

	// ---- adaptive collision ----
	// Where the body is around one bone, in that bone's own space (= CBPC collision sphere space).
	struct BoneFit
	{
		Vec3 center{};       // weighted centre of the vertices that belong to the bone
		float spread{ -1 };  // weighted RMS distance from the centre (< 0 = not enough vertices)
		int verts{ 0 };
	};
	// lower case bone name -> fit. Only bones with a bind transform and >= 12 vertices of weight >= a_minWeight.
	std::map<std::string, BoneFit> FitBones(const Shape& a_shape, const std::vector<Vec3>& a_points, float a_minWeight = 0.4f);

	// How to move a collision sphere of a bone from the reference body to this body:
	// p' = p * k + shift, r' = r * k.
	struct NodeAdapt
	{
		float k{ 1.0f };
		Vec3 shift{};
		bool Neutral() const { return std::fabs(k - 1.0f) < 0.01f && std::fabs(shift.x) < 0.05f && std::fabs(shift.y) < 0.05f && std::fabs(shift.z) < 0.05f; }
	};
	NodeAdapt Adapt(const BoneFit& a_body, const BoneFit& a_reference, float a_minK = 0.6f, float a_maxK = 1.8f);

	bool ReadFile(const std::filesystem::path& a_path, std::vector<std::uint8_t>& a_out, std::size_t a_maxBytes = 64u << 20);
}
