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
}
