#pragma once

#include "CbpcFiles.h"

// Everything NBCPP knows about the user's CBPC setup (read only).

namespace NBCPP
{
	class CbpcData
	{
	public:
		static CbpcData& Get();

		void Scan();  // re-reads all CBPC files in Data/SKSE/Plugins

		std::vector<Cbpc::MapLine> map;            // node -> alias lines from all master configs
		std::vector<Cbpc::BounceFile> bounce;      // every CBPConfig*.txt (incl. conditional, excl. NBCPP files)
		std::vector<Cbpc::CollisionFile> collision;// every CBPCollisionConfig*.txt (excl. NBCPP files)
		AliasMap base;                             // merged non-conditional bounce values
		std::set<std::string> knownAliases;
		int masterFiles{ 0 };

		std::optional<Value> BaseValue(const std::string& a_alias, const std::string& a_param) const;
		std::vector<std::string> BaseParams(const std::string& a_alias) const;
		std::vector<std::string> AliasesForRegion(const std::string& a_region) const;
		std::vector<std::string> NodesForAlias(const std::string& a_alias) const;
		std::vector<std::string> CollisionNodesForRegion(const std::string& a_region) const;
		const Cbpc::CollisionFile* FindCollision(const std::string& a_file) const;
	};

	// ---- condition evaluation (main thread) ----
	Tri Evaluate(const Conditions& a_cond, RE::Actor* a_actor, std::string* a_unknown = nullptr);

	// Collision config CBPC would use for this actor (ignoring NBCPP files). nullptr = none.
	const Cbpc::CollisionFile* CollisionSourceFor(RE::Actor* a_actor);
}
