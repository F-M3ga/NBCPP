#pragma once

// RaceMenu (SKEE) body morph interface, obtained through the SKSE messaging "interface exchange".
// Layout as published by RaceMenu (IPluginInterface / IBodyMorphInterface). NBCPP only READS morph values
// (VisitMorphValues) and checks GetVersion() before use.

namespace SKEE
{
	class IPluginInterface
	{
	public:
		IPluginInterface() = default;
		virtual ~IPluginInterface() = default;
		virtual std::uint32_t GetVersion() = 0;
		virtual void Revert() = 0;
	};

	class IInterfaceMap
	{
	public:
		virtual IPluginInterface* QueryInterface(const char* a_name) = 0;
		virtual bool AddInterface(const char* a_name, IPluginInterface* a_interface) = 0;
		virtual IPluginInterface* RemoveInterface(const char* a_name) = 0;
	};

	struct InterfaceExchangeMessage
	{
		enum : std::uint32_t
		{
			kExchangeInterface = 0x9E3779B9
		};
		IInterfaceMap* interfaceMap = nullptr;
	};

	class IBodyMorphInterface : public IPluginInterface
	{
	public:
		class MorphKeyVisitor
		{
		public:
			virtual void Visit(const char*, float) = 0;
		};
		class StringVisitor
		{
		public:
			virtual void Visit(const char*) = 0;
		};
		class ActorVisitor
		{
		public:
			virtual void Visit(RE::TESObjectREFR*) = 0;
		};
		class MorphValueVisitor
		{
		public:
			virtual void Visit(RE::TESObjectREFR*, const char*, const char*, float) = 0;
		};
		class MorphVisitor
		{
		public:
			virtual void Visit(RE::TESObjectREFR*, const char*) = 0;
		};

		virtual void SetMorph(RE::TESObjectREFR* a_actor, const char* a_morphName, const char* a_morphKey, float a_relative) = 0;
		virtual float GetMorph(RE::TESObjectREFR* a_actor, const char* a_morphName, const char* a_morphKey) = 0;
		virtual void ClearMorph(RE::TESObjectREFR* a_actor, const char* a_morphName, const char* a_morphKey) = 0;
		virtual float GetBodyMorphs(RE::TESObjectREFR* a_actor, const char* a_morphName) = 0;
		virtual void ClearBodyMorphNames(RE::TESObjectREFR* a_actor, const char* a_morphName) = 0;
		virtual void VisitMorphs(RE::TESObjectREFR* a_actor, MorphVisitor& a_visitor) = 0;
		virtual void VisitKeys(RE::TESObjectREFR* a_actor, const char* a_name, MorphKeyVisitor& a_visitor) = 0;
		virtual void VisitMorphValues(RE::TESObjectREFR* a_actor, MorphValueVisitor& a_visitor) = 0;
		virtual void ClearMorphs(RE::TESObjectREFR* a_actor) = 0;
		virtual void ApplyVertexDiff(RE::TESObjectREFR* a_refr, RE::NiAVObject* a_rootNode, bool a_erase = false) = 0;
		virtual void ApplyBodyMorphs(RE::TESObjectREFR* a_refr, bool a_deferUpdate = true) = 0;
		virtual void UpdateModelWeight(RE::TESObjectREFR* a_refr, bool a_immediate = false) = 0;
		virtual void SetCacheLimit(std::size_t a_limit) = 0;
		virtual bool HasMorphs(RE::TESObjectREFR* a_actor) = 0;
		virtual std::uint32_t EvaluateBodyMorphs(RE::TESObjectREFR* a_actor) = 0;
		virtual bool HasBodyMorph(RE::TESObjectREFR* a_actor, const char* a_morphName, const char* a_morphKey) = 0;
		virtual bool HasBodyMorphName(RE::TESObjectREFR* a_actor, const char* a_morphName) = 0;
		virtual bool HasBodyMorphKey(RE::TESObjectREFR* a_actor, const char* a_morphKey) = 0;
		virtual void ClearBodyMorphKeys(RE::TESObjectREFR* a_actor, const char* a_morphKey) = 0;
		virtual void VisitStrings(StringVisitor& a_visitor) = 0;
		virtual void VisitActors(ActorVisitor& a_visitor) = 0;
		virtual std::size_t ClearMorphCache() = 0;
	};
}
