#pragma once

// CBPC's cbpcinterface001.h rewritten with CommonLib types.
// The order of the virtual functions must stay identical to CBPC 1.8.0.

namespace CBPC
{
	struct CBPCMessage
	{
		enum : std::uint32_t
		{
			kMessage_GetInterface = 0x9527C191
		};
		void* (*getApiFunction)(unsigned int revisionNumber) = nullptr;
	};

	class ICBPCInterface001
	{
	public:
		virtual unsigned int getBuildNumber() = 0;
		virtual const char* GetVersion() = 0;
		virtual const char* GetVersionMinor() = 0;
		virtual const char* GetVersionBeta() = 0;
		virtual void ReloadConfig() = 0;
		virtual void StartPhysics(RE::Actor* actor, const char* nodeName) = 0;
		virtual void StopPhysics(RE::Actor* actor, const char* nodeName) = 0;
		virtual bool AttachColliderSphere(RE::Actor* actor, const char* nodeName, RE::NiPoint3 position, float radius, float scaleWeight, std::uint32_t index, bool IsAffectedNodes) = 0;
		virtual bool AttachColliderCapsule(RE::Actor* actor, const char* nodeName, RE::NiPoint3 End1_position, float End1_radius, RE::NiPoint3 End2_position, float End2_radius, float scaleWeight, std::uint32_t index, bool IsAffectedNodes) = 0;
		virtual bool DetachCollider(RE::Actor* actor, const char* nodeName, std::uint32_t type, std::uint32_t index, bool IsAffectedNodes) = 0;
		virtual void ApplyCollisionInterpolation(RE::Actor* actor, const char* uniqueName, std::uint32_t interpolatePercentage) = 0;
		virtual void ApplyBounceInterpolation(RE::Actor* actor, const char* uniqueName, std::uint32_t interpolatePercentage) = 0;
		virtual void RefreshActorBounceSettings(RE::Actor* actor) = 0;
		virtual void RefreshActorCollisionSettings(RE::Actor* actor) = 0;
		virtual void ReloadSystemConfig() = 0;
		virtual void PausePhysics() = 0;
		virtual void ResumePhysics() = 0;
	};

	// Asks CBPC for its interface (after kPostLoad). nullptr when CBPC is missing.
	ICBPCInterface001* GetInterface();
}
