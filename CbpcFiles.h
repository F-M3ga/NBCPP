#pragma once

#include "Conditions.h"
#include "Types.h"

// Reading CBPC config files (read only - NBCPP never changes them) and building collision copies.
// No game dependency, unit testable.

namespace NBCPP::Cbpc
{
	struct MapLine
	{
		std::string node;
		std::string alias;
		Conditions cond;
		std::string file;
	};

	struct BounceFile
	{
		std::string file;      // file name
		bool conditional{ false };
		Conditions cond;
		int priority{ 50 };    // CBPC default
		AliasMap values;
		bool ours{ false };    // written by NBCPP
	};

	struct CollisionFile
	{
		std::string file;
		std::filesystem::path path;
		bool isBase{ false };  // CBPCollisionConfig.txt (used when no conditional one matches)
		Conditions cond;
		int priority{ 0 };
		bool ours{ false };
		std::vector<std::string> nodes;  // node sections with spheres/capsules
	};

	std::vector<MapLine> ParseMasterConfig(const std::string& a_text, const std::string& a_file);
	BounceFile ParseBounceConfig(const std::string& a_text, const std::string& a_file);
	CollisionFile ParseCollisionConfig(const std::string& a_text, const std::string& a_file);

	// Node name from a collision section header like "[NPC L Breast] : 0.5" -> "NPC L Breast".
	std::string HeaderNodeName(const std::string& a_line);

	// Copy of a collision config with new [Options] and scaled sphere/capsule radii.
	// a_radiusFactor(node) returns 1 for unchanged nodes.
	struct CollisionResult
	{
		std::string text;
		int changedNodes{ 0 };
		int clamped{ 0 };  // spheres limited to sane values
		int malformed{ 0 };  // sphere lines from the source that are not 4 numbers each - left out (commented)
		std::string firstMalformed;
	};
	CollisionResult BuildCollisionCopy(const std::string& a_source, const std::string& a_header,
		const std::string& a_conditions, int a_priority, const std::function<float(const std::string&)>& a_radiusFactor);

	// Same, but every sphere / capsule point can be moved and resized:
	// a_fn(node, group, groups, x, y, z, r) - group / groups: position of the point's "a | b" weight group.
	using SphereFn = std::function<void(const std::string&, int, int, float&, float&, float&, float&)>;
	CollisionResult BuildCollisionCopyEx(const std::string& a_source, const std::string& a_header,
		const std::string& a_conditions, int a_priority, const SphereFn& a_fn);
}
