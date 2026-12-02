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

	using ParamsForBone = std::function<const SmpParams*(const std::string& a_bone)>;

	Result Adjust(const std::string& a_xml, const ParamsForBone& a_paramsFor);
}
