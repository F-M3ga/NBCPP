#pragma once

#include "Types.h"

// Text based SMP xml adjuster. It keeps the file byte-for-byte identical except
// for the bones / constraints it changes, so odd but working xml files keep working.

namespace NBCPP::SmpXml
{
	struct Result
	{
		std::string text;
		int bones{ 0 };        // bones changed
		int constraints{ 0 };  // constraints changed
		int skippedOther{ 0 }; // non-generic constraints touching a region (left unchanged)
		std::string error;     // non-empty = failed, text must not be used
	};

	// What to do with one bone: per bone values (applied to the file's value), then region multipliers.
	// Bone values: mass, gravity, linearDamping, angularDamping, friction, rollingFriction, restitution, inertia[X|Y|Z].
	// Joint values (constraint where the bone is bodyA): jointAngularLower/Upper, jointLinearLower/Upper,
	// jointAngular/LinearStiffness, jointAngular/LinearDamping, jointAngular/LinearRest, jointAngular/LinearBounce,
	// each optionally with X/Y/Z (no axis = all three).
	struct BoneTuning
	{
		SmpParams mult;
		std::map<std::string, Num> values;
		bool Neutral() const { return mult.IsNeutral() && values.empty(); }
	};
	using TuningFor = std::function<bool(const std::string& a_bone, BoneTuning& a_out)>;

	Result Adjust(const std::string& a_xml, const TuningFor& a_tuningFor);

	// Dynamic bones (mass > 0) of a file with their values (keys as above, vectors as paramX/Y/Z).
	struct BoneInfo
	{
		std::string name;
		std::map<std::string, float> values;
	};
	std::vector<BoneInfo> Describe(const std::string& a_xml);
	std::vector<std::string> BoneParams();

	// Puts an xml comment right after the xml declaration (first line), for files NBCPP hands out.
	std::string MarkCopy(const std::string& a_xml, const std::string& a_comment);

	// ---- reading a file for the SMP Lab / troubleshooting (read only) ----
	struct ConstraintInfo
	{
		std::string a, b;                     // bodyA, bodyB
		std::map<std::string, float> values;  // jointAngularLowerX, jointAngularStiffnessZ, ... (defaults merged)
	};
	struct ShapeInfo
	{
		std::string kind;   // per-triangle-shape / per-vertex-shape
		std::string name;
		std::vector<std::string> tags, noCollide, canCollide;
	};
	struct FileInfo
	{
		std::vector<BoneInfo> dynamic;           // mass > 0
		std::vector<std::string> kinematic;      // listed bones with mass 0 (follow the animation)
		std::vector<ConstraintInfo> constraints; // generic constraints
		std::vector<ShapeInfo> shapes;
		int otherConstraints{ 0 };               // stiffspring / conetwist
		std::string error;
	};
	FileInfo Read(const std::string& a_xml);

	// Collision shapes with <tag>a_shapeTag</tag>: add no-collide tags, or switch the shapes off
	// (renamed, so FSMP finds no mesh for them). a_changed = shapes changed.
	std::string EditShapes(const std::string& a_xml, const std::string& a_shapeTag, const std::vector<std::string>& a_addNoCollide, bool a_disable, int& a_changed);

	// Joint values for one constraint: plain "param" keys apply to every constraint of the bone,
	// "param@text" only to constraints whose bodyB contains text (later / longer matches win).
	std::map<std::string, Num> JointValuesFor(const std::map<std::string, Num>& a_values, const std::string& a_bodyB);
}
