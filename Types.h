#pragma once

// Shared plain data types (no game dependency, unit testable).

namespace NBCPP
{
	// How a preset value is applied to the user's base value.
	enum class Mode : std::uint8_t
	{
		Absolute,  // 0.5      -> exactly 0.5
		Relative,  // +=0.2    -> base + 0.2   (-=0.2 -> base - 0.2)
		Factor     // x1.5     -> base * 1.5
	};

	struct Num
	{
		Mode mode{ Mode::Absolute };
		float v{ 0.0f };
	};

	// One preset entry: value for actor weight 100 and weight 0 (CBPC interpolates between them).
	struct Entry
	{
		Num w100;
		Num w0;
	};

	// A concrete value as CBPC reads it.
	struct Value
	{
		float w100{ 0.0f };
		float w0{ 0.0f };
	};

	using ParamMap = std::map<std::string, Value>;       // param -> value
	using AliasMap = std::map<std::string, ParamMap>;    // alias -> params
	using EntryParams = std::map<std::string, Entry>;    // param -> entry
	using EntryMap = std::map<std::string, EntryParams>; // selector or alias -> entries

	// SMP multipliers (1 = unchanged).
	struct SmpParams
	{
		float weight{ 1.0f };
		float gravity{ 1.0f };
		float damping{ 1.0f };
		float stiffness{ 1.0f };
		float range{ 1.0f };
		bool frozen{ false };

		bool IsNeutral() const
		{
			auto one = [](float v) { return std::fabs(v - 1.0f) < 1e-4f; };
			return !frozen && one(weight) && one(gravity) && one(damping) && one(stiffness) && one(range);
		}
		std::string Signature() const
		{
			return std::format("w{}g{}d{}s{}r{}f{}", weight, gravity, damping, stiffness, range, frozen ? 1 : 0);
		}
	};

	// Simple mode sliders (factors, 1 = unchanged). Sag / Lift are added (0 = unchanged).
	struct SimpleParams
	{
		float bounce{ 1.0f };      // amplitude
		float upDown{ 1.0f };      // linearZ
		float sideToSide{ 1.0f };  // linearX
		float frontBack{ 1.0f };   // linearY
		float rotation{ 1.0f };    // rotational*
		float stiffness{ 1.0f };   // stiffness*
		float damping{ 1.0f };     // damping*
		float range{ 1.0f };       // *offset*
		float spread{ 1.0f };      // spread forces
		float tipMovement{ 1.0f }; // linear/rotational of chain bones 2+
		float clothed{ 1.0f };     // breastClothedAmplitude
		float lightArmor{ 1.0f };  // breastLightArmoredAmplitude
		float heavyArmor{ 1.0f };  // breastHeavyArmoredAmplitude
		float sag{ 0.0f };         // + gravityBias (pull down)
		float lift{ 0.0f };        // + gravityCorrection (rest position up)
		bool onNormal{ false };    // false: on top of the preset values, true: on your normal (installed) values

		std::string Signature() const
		{
			return std::format("{}{}{}{}{}{}{}{}{}{}{}{}{}|{}|{}|{}", bounce, upDown, sideToSide, frontBack, rotation, stiffness, damping, range, spread,
				tipMovement, clothed, lightArmor, heavyArmor, sag, lift, onNormal ? 1 : 0);
		}

		bool IsNeutral() const
		{
			for (float v : { bounce, upDown, sideToSide, frontBack, rotation, stiffness, damping, range, spread, tipMovement, clothed, lightArmor, heavyArmor }) {
				if (std::fabs(v - 1.0f) > 1e-4f) {
					return false;
				}
			}
			return std::fabs(sag) < 1e-6f && std::fabs(lift) < 1e-6f;
		}
	};

	// SMP tuning of one region for one NPC: multipliers + per bone values ([SMP] "Gen01.mass = x1.2").
	struct SmpTuning
	{
		SmpParams mult;
		EntryMap bones;  // bone selector -> param -> value (weight 100 value is used)

		bool IsNeutral() const { return mult.IsNeutral() && bones.empty(); }
		std::string Signature() const
		{
			std::string s = mult.Signature();
			for (auto& [sel, params] : bones) {
				for (auto& [p, e] : params) {
					s += std::format("|{}.{}={}:{}", sel, p, static_cast<int>(e.w100.mode), e.w100.v);
				}
			}
			return s;
		}
	};

	// Per NPC adjustments on top of the assigned preset of one region.
	struct Tweak
	{
		SimpleParams simple;  // CBPC sliders (on the preset, or on your normal values)
		SmpParams smp;        // SMP multipliers (on the preset's SMP)

		bool IsNeutral() const { return simple.IsNeutral() && smp.IsNeutral(); }
		std::string Signature() const { return simple.Signature() + "#" + smp.Signature(); }
	};
}
