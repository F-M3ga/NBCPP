#include "Diag.h"
#include "Backup.h"
#include "Distribute.h"
#include "Engines.h"
#include "Notify.h"
#include "Perf.h"
#include "CbpcData.h"
#include "Config.h"
#include "Game.h"
#include "Json.h"
#include "Lab.h"
#include "Integrations.h"
#include "Reset.h"
#include "Shape.h"
#include "Log.h"
#include "SMP.h"
#include "Util.h"

namespace NBCPP::Diag
{
	const char* LevelTag(Level a_level)
	{
		switch (a_level) {
		case Level::Ok:
			return "OK  ";
		case Level::Info:
			return "INFO";
		case Level::Warn:
			return "WARN";
		default:
			return "BAD ";
		}
	}

	namespace
	{
		float Avg3(const std::map<std::string, float>& v, const std::string& key, float def = -1.0f)
		{
			float sum = 0.0f;
			int n = 0;
			for (auto ax : { "X", "Y", "Z" }) {
				if (auto it = v.find(key + ax); it != v.end()) {
					sum += it->second;
					++n;
				}
			}
			if (n == 0) {
				if (auto it = v.find(key); it != v.end()) {
					return it->second;
				}
				return def;
			}
			return sum / static_cast<float>(n);
		}

		float Max3(const std::map<std::string, float>& v, const std::string& key)
		{
			float m = 0.0f;
			for (auto ax : { "X", "Y", "Z" }) {
				if (auto it = v.find(key + ax); it != v.end()) {
					m = std::max(m, it->second);
				}
			}
			return m;
		}

		float Get(const std::map<std::string, float>& v, const std::string& key, float def)
		{
			auto it = v.find(key);
			return it == v.end() ? def : it->second;
		}

		bool IsSchlongBone(const std::string& a_name)
		{
			return Util::IContains(a_name, "Genitals0") || Util::IContains(a_name, "Scrot");
		}

		int GenNumber(const std::string& a_name)
		{
			auto p = Util::Lower(a_name).find("genitals0");
			if (p == std::string::npos || p + 9 >= a_name.size()) {
				return 0;
			}
			const char d = a_name[p + 9];
			return d >= '1' && d <= '6' ? d - '0' : 0;
		}

		std::string Fmt(float v)
		{
			return Util::FormatFloat(std::round(v * 1000.0f) / 1000.0f);
		}
	}

	int GenitalDynamicCount(const SmpXml::FileInfo& a_info)
	{
		std::set<int> found;
		for (auto& b : a_info.dynamic) {
			if (int n = GenNumber(b.name)) {
				found.insert(n);
			}
		}
		return static_cast<int>(found.size());
	}

	std::string Fingerprint(const std::string& a_text, const SmpXml::FileInfo& a_info)
	{
		const auto head = a_text.substr(0, std::min<std::size_t>(a_text.size(), 600));
		if (head.find(kMarker) != std::string::npos) {
			return head.find("SMP Editor") != std::string::npos ? "NBCPP SMP Editor file" : "NBCPP file";
		}
		bool lag = false;
		float maxDamp = 0.0f;
		for (auto& c : a_info.constraints) {
			if (!IsSchlongBone(c.a)) {
				continue;
			}
			if (Util::IContains(c.b, "GenitalsLag")) {
				lag = true;
			}
			maxDamp = std::max(maxDamp, Max3(c.values, "jointAngularDamping"));
		}
		float inertia = -1.0f;
		int n = 0;
		for (auto& b : a_info.dynamic) {
			if (GenNumber(b.name) >= 2) {
				const float i = Avg3(b.values, "inertia");
				if (i >= 0.0f) {
					inertia = (inertia < 0.0f ? 0.0f : inertia) + i;
					++n;
				}
			}
		}
		if (n) {
			inertia /= static_cast<float>(n);
		}
		if (lag) {
			return "GT Softbody / Zork style (follows GenitalsLag bones)";
		}
		if (n && inertia <= 2.0f && maxDamp >= 30.0f) {
			return "Schlong Physics Swapper style (light bones, very strong joint damping)";
		}
		if (GenitalDynamicCount(a_info) == 0) {
			return a_info.dynamic.empty() ? "no moving bones" : "no moving schlong bones";
		}
		return "other";
	}

	std::vector<Finding> AnalyzeXml(const SmpXml::FileInfo& a_info, const std::string& a_fileName)
	{
		std::vector<Finding> out;
		if (!a_info.error.empty()) {
			out.push_back({ Level::Bad, "cannot be read: " + a_info.error });
			return out;
		}
		std::map<std::string, const SmpXml::BoneInfo*> bones;
		for (auto& b : a_info.dynamic) {
			bones[b.name] = &b;
		}
		const int gens = GenitalDynamicCount(a_info);
		const bool genitalFile = gens > 0 || Util::IContains(a_fileName, "Genital");
		if (genitalFile && gens < 6) {
			std::string missing;
			for (int i = 1; i <= 6; ++i) {
				bool has = std::any_of(a_info.dynamic.begin(), a_info.dynamic.end(), [&](const SmpXml::BoneInfo& b) { return GenNumber(b.name) == i; });
				if (!has) {
					missing += (missing.empty() ? "Genitals0" : ", 0") + std::to_string(i);
				}
			}
			out.push_back({ Env::SPSLoaded() ? Level::Bad : Level::Warn,
				std::format("only {}/6 schlong bones move (not: {}). Schlong Physics Swapper needs 6/6, otherwise 'SMP not proven 5/6' / SPS-022 and it keeps rebuilding.", gens, missing) });
		}

		// light bones + strong joint damping = trembles every frame (the cause found with the SPS soft xml)
		int shaky = 0;
		std::string example;
		float worst = 0.0f;
		for (auto& c : a_info.constraints) {
			auto it = bones.find(c.a);
			if (it == bones.end() || !IsSchlongBone(c.a)) {
				continue;
			}
			const float inertia = Avg3(it->second->values, "inertia");
			const float damp = Max3(c.values, "jointAngularDamping");
			if (inertia <= 0.0f || damp <= 0.0f) {
				continue;
			}
			const float ratio = damp / inertia;
			if (ratio > 20.0f) {
				++shaky;
				if (ratio > worst) {
					worst = ratio;
					example = std::format("{} -> {}: joint damping {} vs inertia {}", c.a, c.b, Fmt(damp), Fmt(inertia));
				}
			}
		}
		if (shaky) {
			out.push_back({ Level::Warn, std::format("{} joint(s) with damping much higher than the bone's inertia (worst x{:.0f}, {}). "
													 "Light bones with strong damping tremble every frame - SMP Editor: raise Inertia or lower Damping, or use a GT-style base.",
											 shaky, worst, example) });
		}

		// almost no swing room
		int tiny = 0;
		for (auto& c : a_info.constraints) {
			if (!IsSchlongBone(c.a) || Util::IContains(c.b, "Lag")) {
				continue;
			}
			const float x = Get(c.values, "jointAngularUpperX", 0) - Get(c.values, "jointAngularLowerX", 0);
			const float z = Get(c.values, "jointAngularUpperZ", 0) - Get(c.values, "jointAngularLowerZ", 0);
			if (x < 0.05f && z < 0.05f) {
				++tiny;
			}
		}
		if (tiny) {
			out.push_back({ Level::Info, std::format("{} schlong joint(s) can hardly bend (angle limits under 0.05) - looks stiff.", tiny) });
		}

		// mass / gravity
		float mn = 1e9f, mx = 0.0f;
		int gravZero = 0, gravCount = 0;
		for (auto& b : a_info.dynamic) {
			if (!GenNumber(b.name)) {
				continue;
			}
			const float m = Get(b.values, "mass", 0);
			mn = std::min(mn, m);
			mx = std::max(mx, m);
			++gravCount;
			if (std::fabs(Get(b.values, "gravity", 1.0f)) < 1e-4f) {
				++gravZero;
			}
		}
		if (gravCount && mn > 0.0f && mx / mn > 6.0f) {
			out.push_back({ Level::Warn, std::format("schlong bone masses differ a lot ({} .. {}) - the heavy bone yanks the light ones.", Fmt(mn), Fmt(mx)) });
		}
		if (gravCount && gravZero == gravCount) {
			out.push_back({ Level::Info, "gravity 0 on every schlong bone - it does not hang by itself, only springs (SMP Editor: Gravity 0.5-0.8 for more sag)." });
		}

		// collision
		std::string tags;
		bool shape = false;
		for (auto& s : a_info.shapes) {
			bool genital = std::any_of(s.tags.begin(), s.tags.end(), [](const std::string& t) { return Util::IContains(t, "Genital"); });
			if (!genital) {
				continue;
			}
			shape = true;
			for (auto& t : s.noCollide) {
				if (!Util::IContains(tags, t)) {
					tags += (tags.empty() ? "" : ", ") + t;
				}
			}
		}
		if (genitalFile) {
			out.push_back({ Level::Info, shape ? "collision: ignores " + (tags.empty() ? std::string("nothing") : tags) : "no collision shape with tag Genitals" });
		}
		if (out.empty() || std::none_of(out.begin(), out.end(), [](const Finding& f) { return f.level >= Level::Warn; })) {
			out.insert(out.begin(), { Level::Ok, std::format("{} moving bone(s), {} joint(s) - no known problem pattern.", a_info.dynamic.size(), a_info.constraints.size()) });
		}
		return out;
	}

	std::vector<FileCheck> CheckSmpFiles()
	{
		std::vector<std::string> names{ "MaleGenitalsSoft.xml", "MaleGenitals.xml" };
		std::error_code ec;
		for (std::filesystem::directory_iterator it(kHdtDir, ec), end; !ec && it != end; it.increment(ec)) {
			const auto fn = it->path().filename().string();
			const auto l = Util::Lower(fn);
			if (it->is_regular_file() && l.ends_with(".xml") && (Util::IContains(l, "genital") || Util::IContains(l, "schlong") || Util::IContains(l, "sos")) &&
				std::none_of(names.begin(), names.end(), [&](const std::string& n) { return Util::IEquals(n, fn); }) && names.size() < 14) {
				names.push_back(fn);
			}
		}
		std::vector<FileCheck> out;
		for (auto& n : names) {
			FileCheck c;
			c.name = n;
			std::string text;
			c.found = Util::ReadText(kHdtDir / n, text);
			if (c.found) {
				auto info = SmpXml::Read(text);
				c.fingerprint = Fingerprint(text, info);
				c.dynamic = static_cast<int>(info.dynamic.size());
				c.gens = GenitalDynamicCount(info);
				c.constraints = static_cast<int>(info.constraints.size());
				c.findings = AnalyzeXml(info, n);
			}
			out.push_back(std::move(c));
		}
		return out;
	}

	// ------------------------------------------------------------------ FSMP settings
	namespace
	{
		bool Interesting(const std::string& a_key)
		{
			const auto k = Util::Lower(a_key);
			for (auto w : { "autoadjust", "fps", "iteration", "substep", "skeleton", "timestep", "distance", "wind", "smpenabled" }) {
				if (k.find(w) != std::string::npos) {
					return true;
				}
			}
			return false;
		}

		void Flatten(const Json::Value& v, const std::string& path, std::vector<std::pair<std::string, std::string>>& out)
		{
			if (out.size() > 40) {
				return;
			}
			if (v.IsObject() || v.IsArray()) {
				for (std::size_t i = 0; i < v.items.size(); ++i) {
					const auto key = v.IsObject() ? v.keys[i] : std::to_string(i);
					Flatten(v.items[i], path.empty() ? key : path + "." + key, out);
				}
				return;
			}
			if (!Interesting(path)) {
				return;
			}
			std::string val = v.IsString() ? v.s : v.IsBool() ? (v.b ? "true" : "false") : v.IsNumber() ? Util::FormatFloat(static_cast<float>(v.n)) : "null";
			out.emplace_back(path, val);
		}

		void ScanXmlValues(const std::string& text, std::vector<std::pair<std::string, std::string>>& out)
		{
			for (std::size_t p = 0; (p = text.find('<', p)) != std::string::npos && out.size() < 40; ++p) {
				auto gt = text.find('>', p);
				if (gt == std::string::npos) {
					break;
				}
				const auto tag = text.substr(p + 1, gt - p - 1);
				if (tag.empty() || tag[0] == '/' || tag[0] == '?' || tag[0] == '!' || tag.find(' ') != std::string::npos || tag.back() == '/') {
					continue;
				}
				const auto close = text.find("</" + tag + ">", gt);
				if (close == std::string::npos || close - gt > 40) {
					continue;
				}
				if (Interesting(tag)) {
					out.emplace_back(tag, Util::Trim(text.substr(gt + 1, close - gt - 1)));
				}
			}
		}
	}

	FsmpConfig ReadFsmpConfig()
	{
		FsmpConfig cfg;
		const std::filesystem::path candidates[] = {
			kHdtDir / "configs.json", kHdtDir / "userConfigs.json", kHdtDir / "configs.xml",
			kPluginDir / "hdtSMP64" / "configs.json", kPluginDir / "hdtSMP64" / "userConfigs.json"
		};
		for (auto& p : candidates) {
			std::string text;
			if (!Util::ReadText(p, text)) {
				continue;
			}
			cfg.files.push_back(p.lexically_relative("Data").string());
			std::vector<std::pair<std::string, std::string>> vals;
			if (Util::IEquals(p.extension().string(), ".json")) {
				Json::Value root;
				std::string err;
				if (!Json::Parse(text, root, err)) {
					cfg.findings.push_back({ Level::Warn, p.filename().string() + " cannot be read: " + err });
					continue;
				}
				Flatten(root, {}, vals);
			} else {
				ScanXmlValues(text, vals);
			}
			for (auto& [k, v] : vals) {
				cfg.values.emplace_back(p.filename().string() + ": " + k, v);
				const auto lk = Util::Lower(k);
				if (lk.find("autoadjust") != std::string::npos && (Util::IEquals(v, "true") || v == "1")) {
					cfg.findings.push_back({ Level::Warn, "FSMP 'auto adjust max SMP NPCs' is ON (" + p.filename().string() +
															  ") - it switches physics on/off with your FPS (pops, twitches). Turn it off in the FSMP MCM." });
				}
				if (lk.find("min-fps") != std::string::npos || lk.find("minfps") != std::string::npos) {
					float minFps{};
					auto last = LastJitter();
					if (Util::ParseFloat(v, minFps) && last.valid && !last.phases.empty() && last.phases[0].fps > 1.0f && last.phases[0].fps < minFps - 2.0f) {
						cfg.findings.push_back({ Level::Info, std::format("FSMP min-fps is {} but you had {:.0f} FPS: below min-fps FSMP slows physics down (slow motion), it does not cause trembling.",
																  v, last.phases[0].fps) });
					}
				}
			}
		}
		if (cfg.files.empty()) {
			cfg.findings.push_back({ Level::Info, "no FSMP configs.json / configs.xml found as loose file (inside a BSA or another location)." });
		}
		return cfg;
	}

	// ------------------------------------------------------------------ setup checks
	std::vector<Finding> CheckSetup()
	{
		std::vector<Finding> out;
		std::error_code ec;
		const bool fsmp = Env::FSMPLoaded();
		if (std::filesystem::exists(kPluginDir / "SMPFixes.dll", ec) || Env::ModuleLoaded("SMPFixes.dll")) {
			out.push_back({ fsmp ? Level::Bad : Level::Warn, "SMPFixes.dll found (it comes with GT Softbody .338 and older packs). It was made for old HDT-SMP and does not belong "
															 "with Faster HDT-SMP 4.x - hide it in MO2 (Data tab > right-click > Hide) or untick that part of the GT installer." });
		}
		if (Shape::ShapePhysicsPresent()) {
			const auto ss = Shape::Get();
			out.push_back({ ss.enabled && !ss.yieldToShapePhysics ? Level::Warn : Level::Info,
				ss.enabled && !ss.yieldToShapePhysics ? "The Shape Physics mod is installed and NBCPP shape mode also drives breasts/butt/belly/thighs - both change the same physics (twitches). Turn on 'Leave ... to the Shape Physics mod' (Adaptive Physics to Shape > Advanced) or disable one."
													 : "The Shape Physics mod is installed: NBCPP leaves its zones (breasts, butt, belly, thighs) to it. Do not also give those zones NBCPP SMP presets on the same characters." });
		}
		if (Shape::Get().enabled && Shape::CbpcApiState() == 0) {
			out.push_back({ Level::Warn, "Shape mode CBPC needs a CBPC version with bounce interpolation (CBPCPluginScript.ApplyBounceInterpolation) - update CBPC. SMP blending still works." });
		}
		if (Env::OldNbppLoaded()) {
			out.push_back({ Level::Bad, "the old NBPP.dll is active - disable the old NBPP mod, both change the same physics." });
		}
		if (std::filesystem::exists(kHdtDir / "hdtSOSSMP.xml", ec)) {
			out.push_back({ Level::Info, "hdtSOSSMP.xml present (old SOS SMP file) - harmless unless a SOS mesh still points to it." });
		}
		// GT Softbody: its reset hotkey is the console key
		for (auto& c : CheckSmpFiles()) {
			if (c.found && Util::IContains(c.fingerprint, "GT Softbody")) {
				out.push_back({ Level::Info, "GT Softbody style file in use (" + c.name + "): its physics-reset hotkey defaults to ~ (the console key) - opening the console then resets physics. Change it in its MCM if that bothers you." });
				break;
			}
		}
		if (Env::SPSLoaded()) {
			out.push_back({ Level::Info, "Schlong Physics Swapper: soft = SMP (MaleGenitalsSoft.xml / MaleGenitals.xml), erect = CBPC (UBEPS aliases). It needs all 6 Genitals bones moving in the SMP file." });
		}

		// CBPC: aliases with spaces + nodes mapped by several master configs
		auto& data = CbpcData::Get();
		int spaced = 0;
		std::string spacedExample;
		for (std::filesystem::directory_iterator it(kPluginDir, ec), end; !ec && it != end; it.increment(ec)) {
			const auto l = Util::Lower(it->path().filename().string());
			if (!it->is_regular_file() || !l.starts_with("cbpconfig") || !l.ends_with(".txt") || l.starts_with("cbpconfig_nbcpp_")) {
				continue;
			}
			std::ifstream f(it->path());
			std::string line;
			while (std::getline(f, line)) {
				line = Util::Trim(line);
				if (line.empty() || line[0] == '#' || line[0] == ';' || line.find('=') != std::string::npos) {
					continue;
				}
				auto tokens = Util::SplitWs(line);
				if (tokens.size() >= 3 && tokens[0].find('.') == std::string::npos) {
					for (std::size_t i = 1; i < tokens.size(); ++i) {
						if (tokens[i].find('.') != std::string::npos && !std::isdigit(static_cast<unsigned char>(tokens[i][0])) && tokens[i][0] != '-') {
							++spaced;
							if (spacedExample.empty()) {
								spacedExample = it->path().filename().string() + ": " + line.substr(0, 60);
							}
							break;
						}
					}
				}
			}
		}
		if (spaced) {
			out.push_back({ Level::Warn, std::format("{} CBPC line(s) use an alias with a space (e.g. {}) - CBPC cannot read those, they do nothing. NBCPP skips such aliases.", spaced, spacedExample) });
		}
		std::map<std::string, std::set<std::string>> byNode;  // node -> files (unconditional lines)
		for (auto& m : data.map) {
			if (m.cond.Empty()) {
				byNode[m.node].insert(m.file);
			}
		}
		int multi = 0;
		std::string multiExample;
		for (auto& [node, files] : byNode) {
			if (files.size() > 1) {
				++multi;
				if (multiExample.empty() || Util::IContains(node, "Genitals")) {
					std::string fl;
					for (auto& f : files) {
						fl += (fl.empty() ? "" : " + ") + f;
					}
					multiExample = node + " in " + fl;
				}
			}
		}
		if (multi) {
			out.push_back({ Level::Warn, std::format("{} CBPC node(s) are mapped by more than one master config (e.g. {}). Only one mapping is used (usually the last file) - "
													 "if a schlong mod does nothing, this is why.", multi, multiExample) });
		}
		if (out.empty()) {
			out.push_back({ Level::Ok, "no known conflicts found." });
		}
		return out;
	}

	// ------------------------------------------------------------------ jitter meter
	JitterBone AnalyzeTrack(const std::string& a_bone, const std::vector<std::array<float, 3>>& a_pos)
	{
		JitterBone r;
		r.bone = a_bone;
		r.samples = static_cast<int>(a_pos.size());
		if (a_pos.size() < 3) {
			return r;
		}
		constexpr float eps = 0.004f;
		int pairs = 0, reversals = 0;
		double stepSum = 0.0;
		std::array<float, 3> lo = a_pos[0], hi = a_pos[0];
		std::array<float, 3> prev{ 0, 0, 0 };
		std::array<bool, 3> hasPrev{ false, false, false };
		for (std::size_t i = 1; i < a_pos.size(); ++i) {
			float len2 = 0.0f;
			for (int a = 0; a < 3; ++a) {
				const float d = a_pos[i][a] - a_pos[i - 1][a];
				len2 += d * d;
				lo[a] = std::min(lo[a], a_pos[i][a]);
				hi[a] = std::max(hi[a], a_pos[i][a]);
				if (std::fabs(d) <= eps) {
					hasPrev[a] = false;  // standing still breaks the chain
					continue;
				}
				if (hasPrev[a]) {
					++pairs;
					if ((d > 0.0f) != (prev[a] > 0.0f)) {
						++reversals;
					}
				}
				prev[a] = d;
				hasPrev[a] = true;
			}
			stepSum += std::sqrt(len2);
		}
		r.reversals = pairs ? static_cast<float>(reversals) / static_cast<float>(pairs) : 0.0f;
		r.step = static_cast<float>(stepSum / static_cast<double>(a_pos.size() - 1));
		r.range = std::sqrt((hi[0] - lo[0]) * (hi[0] - lo[0]) + (hi[1] - lo[1]) * (hi[1] - lo[1]) + (hi[2] - lo[2]) * (hi[2] - lo[2]));
		return r;
	}

	namespace
	{
		using Clock = std::chrono::steady_clock;

		enum class Phase { Wait, A, Settle, B, Done };

		std::mutex g_jLock;
		std::atomic<bool> g_jRunning{ false };
		std::atomic<std::uint64_t> g_jGen{ 0 };
		bool g_jAB{ false };
		float g_jSeconds{ 5.0f };
		Phase g_phase{ Phase::Wait };
		Clock::time_point g_phaseStart{}, g_last{}, g_unpausedSince{};
		std::vector<std::string> g_jBones;  // bones found on the character
		std::vector<std::vector<std::array<float, 3>>> g_tracks;
		std::vector<float> g_frameMs;
		JitterResult g_result, g_building;
		std::string g_progress = "Not run yet.";

		const std::vector<std::string> kTrackBones{
			"NPC Genitals01 [Gen01]", "NPC Genitals02 [Gen02]", "NPC Genitals03 [Gen03]",
			"NPC Genitals04 [Gen04]", "NPC Genitals05 [Gen05]", "NPC Genitals06 [Gen06]"
		};

		bool PhaseJitter(const JitterPhase& p)
		{
			return std::any_of(p.bones.begin(), p.bones.end(), [](const JitterBone& b) { return b.samples > 60 && b.reversals > 0.4f && b.step > 0.02f; });
		}

		JitterPhase FinishPhase(const std::string& a_label, float a_seconds)
		{
			JitterPhase p;
			p.label = a_label;
			p.seconds = a_seconds;
			for (std::size_t i = 0; i < g_jBones.size(); ++i) {
				p.bones.push_back(AnalyzeTrack(g_jBones[i], g_tracks[i]));
				g_tracks[i].clear();
			}
			if (!g_frameMs.empty()) {
				double sum = 0.0;
				for (float ms : g_frameMs) {
					sum += ms;
					p.worstMs = std::max(p.worstMs, ms);
					if (ms > 100.0f) {
						++p.hitches;
					}
				}
				p.fps = sum > 0.0 ? static_cast<float>(1000.0 * static_cast<double>(g_frameMs.size()) / sum) : 0.0f;
			}
			g_frameMs.clear();
			p.jitter = PhaseJitter(p);
			return p;
		}

		void Verdict(JitterResult& r)
		{
			if (r.phases.empty()) {
				r.verdict = "No result.";
				return;
			}
			const auto& a = r.phases[0];
			std::string v;
			if (r.phases.size() >= 2) {
				const auto& b = r.phases[1];
				if (a.jitter && !b.jitter) {
					v = "TREMBLING COMES FROM SMP (the physics xml): it stops when SMP is off. Fix it in the SMP Editor (raise Inertia / lower Damping, or a GT-style base like NBCPP_Schlong_Stable_6of6).";
				} else if (a.jitter && b.jitter) {
					v = "Still trembling with SMP off: not the SMP xml. Look at CBPC (erect / UBEPS config, Troubleshoot: Inspect Body Physics tab), the animation or the mesh.";
				} else if (b.jitter) {
					v = "Trembling only with SMP off - CBPC or the animation moves it.";
				} else {
					v = "No trembling measured. If you still see it, run the test again while it happens.";
				}
			} else {
				v = a.jitter ? "TREMBLING measured (fast back-and-forth every frame). Run the A/B test to see whether SMP causes it." :
				               "No trembling measured (smooth movement). If you still see it, run the test again while it happens.";
			}
			int hitches = 0;
			for (auto& p : r.phases) {
				hitches += p.hitches;
			}
			if (hitches > 2) {
				v += std::format(" Also {} frame(s) over 100 ms: those are stutters (game / script load), they look like a twitch but are not physics.", hitches);
			}
			r.verdict = v;
		}

		void Finish(bool a_restoreSmp)
		{
			if (a_restoreSmp && !g_jBones.empty()) {
				if (auto pc = RE::PlayerCharacter::GetSingleton()) {
					SMP::TogglePhysics(pc, g_jBones, true, [](std::vector<bool>) {});
				}
			}
			Verdict(g_building);
			g_building.valid = true;
			g_result = g_building;
			g_phase = Phase::Done;
			g_jRunning = false;
			g_progress = "Done: " + g_result.verdict;
			Log::Info("Jitter meter: " + g_result.verdict);
		}

		// main thread, several times per frame (only the first call of a frame counts)
		void Sample()
		{
			std::lock_guard l(g_jLock);
			if (!g_jRunning || g_phase == Phase::Done) {
				return;
			}
			const auto now = Clock::now();
			if (g_last != Clock::time_point{} && now - g_last < std::chrono::microseconds(1500)) {
				return;  // same frame
			}
			auto ui = RE::UI::GetSingleton();
			if (ui && ui->GameIsPaused()) {
				g_last = {};
				g_unpausedSince = {};
				if (g_phase == Phase::Wait) {
					g_progress = "Waiting - close the menu, the measuring starts 1 s after the game runs.";
				}
				return;
			}
			if (g_unpausedSince == Clock::time_point{}) {
				g_unpausedSince = now;
			}
			auto pc = RE::PlayerCharacter::GetSingleton();
			auto root = pc ? pc->Get3D(false) : nullptr;
			if (!root) {
				g_last = {};
				return;
			}
			if (g_phase == Phase::Wait) {
				if (now - g_unpausedSince < std::chrono::seconds(1)) {
					return;
				}
				g_jBones.clear();
				for (auto& b : kTrackBones) {
					if (root->GetObjectByName(RE::BSFixedString(b))) {
						g_jBones.push_back(b);
					}
				}
				if (g_jBones.empty()) {
					g_building.phases.clear();
					g_building.verdict = "No schlong bones (NPC Genitals01-06) on your character - nothing to measure.";
					g_building.valid = true;
					g_result = g_building;
					g_jRunning = false;
					g_phase = Phase::Done;
					g_progress = g_result.verdict;
					return;
				}
				g_tracks.assign(g_jBones.size(), {});
				g_frameMs.clear();
				g_phase = Phase::A;
				g_phaseStart = now;
				g_last = {};
				g_progress = "Measuring (normal)...";
			}
			if (g_phase == Phase::Settle) {
				if (now - g_phaseStart >= std::chrono::milliseconds(1200)) {
					g_phase = Phase::B;
					g_phaseStart = now;
					g_last = {};
					g_progress = "Measuring (SMP off)...";
				}
				return;
			}
			if (g_last != Clock::time_point{}) {
				g_frameMs.push_back(std::chrono::duration<float, std::milli>(now - g_last).count());
			}
			g_last = now;
			auto pelvis = root->GetObjectByName(RE::BSFixedString("NPC Pelvis [Pelv]"));
			const auto& pw = pelvis ? pelvis->world : root->world;
			const auto inv = pw.rotate.Transpose();
			for (std::size_t i = 0; i < g_jBones.size(); ++i) {
				if (auto node = root->GetObjectByName(RE::BSFixedString(g_jBones[i]))) {
					RE::NiPoint3 d = node->world.translate - pw.translate;
					RE::NiPoint3 local = inv * d;
					g_tracks[i].push_back({ local.x, local.y, local.z });
				}
			}
			const auto elapsed = std::chrono::duration<float>(now - g_phaseStart).count();
			if (elapsed < g_jSeconds) {
				return;
			}
			if (g_phase == Phase::A) {
				g_building.phases.push_back(FinishPhase("normal", elapsed));
				if (g_jAB && Env::FSMPLoaded()) {
					SMP::TogglePhysics(pc, g_jBones, false, [](std::vector<bool>) {});
					g_phase = Phase::Settle;
					g_phaseStart = now;
					g_progress = "Switching SMP off for the schlong...";
					return;
				}
				Finish(false);
			} else if (g_phase == Phase::B) {
				g_building.phases.push_back(FinishPhase("SMP off", elapsed));
				Finish(true);
			}
		}

		void Poster(std::uint64_t a_gen)
		{
			const auto deadline = Clock::now() + std::chrono::minutes(10);
			while (g_jRunning && g_jGen == a_gen && Clock::now() < deadline) {
				std::this_thread::sleep_for(std::chrono::milliseconds(3));
				if (auto task = SKSE::GetTaskInterface()) {
					task->AddTask([]() {
						NBCPP_TRY_BEGIN
						Sample();
						NBCPP_TRY_END("jitter sample")
					});
				}
			}
			if (g_jRunning && g_jGen == a_gen) {
				std::lock_guard l(g_jLock);
				g_jRunning = false;
				g_progress = "Stopped: the game did not run for 10 minutes.";
			}
		}
	}

	std::string StartJitter(bool a_ab, float a_seconds)
	{
		{
			std::lock_guard l(g_jLock);
			if (g_jRunning) {
				return "The jitter meter is already running.";
			}
			g_jAB = a_ab;
			g_jSeconds = std::clamp(a_seconds, 2.0f, 30.0f);
			g_phase = Phase::Wait;
			g_last = {};
			g_unpausedSince = {};
			g_building = {};
			g_jRunning = true;
			g_progress = "Waiting - close the menu, the measuring starts 1 s after the game runs.";
		}
		const auto gen = ++g_jGen;
		std::thread(Poster, gen).detach();
		return a_ab ? std::format("Jitter A/B test armed: close the menu and stand still. {:.0f} s normal, then {:.0f} s with the schlong's SMP off.", a_seconds, a_seconds) :
		              std::format("Jitter meter armed: close the menu and stand still ({:.0f} s).", a_seconds);
	}

	void StopJitter()
	{
		std::lock_guard l(g_jLock);
		if (g_jRunning && (g_phase == Phase::Settle || g_phase == Phase::B) && !g_jBones.empty()) {
			if (auto pc = RE::PlayerCharacter::GetSingleton()) {
				SMP::TogglePhysics(pc, g_jBones, true, [](std::vector<bool>) {});
			}
		}
		g_jRunning = false;
		++g_jGen;
		g_progress = "Stopped.";
	}

	bool JitterRunning()
	{
		return g_jRunning;
	}

	std::string JitterProgress()
	{
		std::lock_guard l(g_jLock);
		return g_progress;
	}

	JitterResult LastJitter()
	{
		std::lock_guard l(g_jLock);
		return g_result;
	}

	// ------------------------------------------------------------------ report
	std::string WriteDiagnose()
	{
		std::ostringstream out;
		NBCPP_TRY_BEGIN
		out << "# " << kMarker << " - NBCPP troubleshooting report (Diagnose.txt)\n";
		out << Env::Describe() << "\n";
		out << "Output folder: " << (Config().outputFolder.empty() ? "(not set)" : Config().outputFolder) << "\n";

		out << "\n[Physics files the game sees]\n";
		for (auto& c : CheckSmpFiles()) {
			if (!c.found) {
				out << c.name << ": not found as loose file\n";
				continue;
			}
			out << std::format("{}: {} | {} moving bones, {}/6 Genitals, {} joints\n", c.name, c.fingerprint, c.dynamic, c.gens, c.constraints);
			for (auto& f : c.findings) {
				out << "  " << LevelTag(f.level) << " " << f.text << "\n";
			}
		}

		out << "\n[NBCPP 1.4: Quick distribute / Performance / Backups / Notifications]\n";
		out << Distribute::Status() << "\n";
		{
			const auto act = Distribute::Active();
			for (auto& g : act.groups) {
				std::string parts;
				for (auto& [r, p] : g.regions) {
					parts += std::format("{}{}={}~{}", parts.empty() ? "" : ", ", r, p.low.empty() ? "normal" : p.low, p.high.empty() ? "normal" : p.high);
				}
				out << std::format("  group '{}' {} prio {} who {} blend {}: {} | {}\n", g.name, g.enabled ? "on" : "off", g.priority, Distribute::WhoName(g.who),
					g.blend == Distribute::kBody ? std::format("body/{}", g.steps) : std::string("weight"), parts.empty() ? "(no presets)" : parts, g.Conditions().empty() ? "MATCHES NOBODY" : g.Conditions());
			}
		}
		out << Perf::StatsText() << "\n";
		out << Backup::Status() << " - " << Backup::BackupDir().string() << "\n";
		out << Notify::Status() << "\n";
		out << std::format("Futa characters known: {} | characters with an engine-per-region override: {}\n", Futa::Count(), Engine::Count());

		out << "\n[FSMP settings]\n";
		auto fsmp = ReadFsmpConfig();
		for (auto& f : fsmp.files) {
			out << "file: " << f << "\n";
		}
		for (auto& [k, v] : fsmp.values) {
			out << "  " << k << " = " << v << "\n";
		}
		for (auto& f : fsmp.findings) {
			out << "  " << LevelTag(f.level) << " " << f.text << "\n";
		}

		out << "\n[Setup checks]\n";
		for (auto& f : CheckSetup()) {
			out << LevelTag(f.level) << " " << f.text << "\n";
		}

		out << "\n[Jitter meter]\n";
		auto j = LastJitter();
		if (!j.valid) {
			out << "not run (NBCPP menu > Troubleshoot: Simple Info > Measure trembling, or console: nbcpp jitter ab)\n";
		} else {
			out << j.verdict << "\n";
			for (auto& p : j.phases) {
				out << std::format("  {}: {:.1f} s, {:.0f} FPS, {} hitch(es), worst frame {:.0f} ms{}\n", p.label, p.seconds, p.fps, p.hitches, p.worstMs, p.jitter ? " - TREMBLING" : "");
				for (auto& b : p.bones) {
					out << std::format("    {}: turn-arounds {:.0f}%, step {:.3f}, range {:.2f} ({} frames)\n", b.bone, b.reversals * 100.0f, b.step, b.range, b.samples);
				}
			}
		}

		out << "\n[SMP Editor]\n";
		auto s = Lab::Get();
		out << "file " << s.file << ", base " << (s.base.empty() ? "(game file)" : s.base) << ", live " << (Lab::LiveActive() ? "ON" : "off") << "\n";
		out << Lab::LiveStatus() << "\n";
		for (auto& l : Lab::BakeStatus()) {
			out << "baked: " << l << "\n";
		}
		for (auto& f : Lab::PlayerFiles()) {
			out << "player uses: " << f << "\n";
		}

		out << "\n[Shape mode]\n" << Shape::Status() << "\n";
		{
			const auto ss = Shape::Get();
			for (int z = 0; z < Shape::kZones; ++z) {
				const auto& c = ss.zones[static_cast<std::size_t>(z)];
				auto [lo, hi] = Shape::Thresholds(ss, z);
				out << std::format("  {}: {} region {} small '{}' large '{}' {} {:.2f}..{:.2f} steps {} cbpc {} smp {}\n", Shape::ZoneName(z), c.enabled ? "ON" : "off", c.region, c.small, c.large,
					c.autoThresholds ? "auto" : "manual", lo, hi, Shape::StepsFor(ss, z), c.cbpc, c.smp);
			}
			for (auto& b : Shape::Bodies()) {
				out << "  body " << b.file << " (" << b.users << "): " << b.status << "\n";
			}
			for (auto& a : Shape::Actors()) {
				out << "  " << a.name << " [" << a.source << "]";
				for (int z = 0; z < Shape::kZones; ++z) {
					const auto zi = static_cast<std::size_t>(z);
					if (a.size[zi] >= 0.0f) {
						out << std::format(" {}={:.2f}/s{}/c{}", Shape::ZoneName(z), a.size[zi], a.step[zi], a.cbpcApplied[zi]);
					}
				}
				out << (a.note.empty() ? "" : " NOTE: " + a.note) << "\n";
				if (auto c = Shape::CollisionAdaptFor(a.id); c && !c->reference.empty()) {
					out << "    collision vs " << c->reference << ": " << c->nodes.size() << " bones fitted; " << (c->signature.empty() ? "unchanged" : c->signature) << "\n";
				}
			}
		}
		out << std::format("  adaptive collision: {} (mode {}, x{:.2f}..x{:.2f}, every {:.0f} s)\n", Shape::AdaptiveCollisionActive() ? "active" : "inactive",
			Shape::Get().collisionMode, Shape::Get().collisionMinK, Shape::Get().collisionMaxK, Shape::Get().collisionDelay);
		out << "\n[GT Softbody]\n";
		for (auto& f : GT::Checks()) {
			out << LevelTag(f.level) << " " << f.text << "\n";
		}
		out << "last: " << GT::LastStatus() << "\n";
		out << "\n[OStim scenes]\n";
		{
			const auto sc = Scenes::Get();
			std::string why;
			out << std::format("installed {} enabled {} mode {} smp-switch {}{}\n", Scenes::OStimInstalled(), sc.enabled, static_cast<int>(sc.mode), Scenes::SmpSwitchAvailable(&why), why.empty() ? "" : " (" + why + ")");
			out << std::format("complete ignore in scenes {} | pre-NBCPP physics {} | CBPC reloads held now {} | scene guard: tracked {}\n", sc.ignoreNbcpp, sc.preNbcpp,
				Scenes::HoldCbpcReload(), Scenes::ActiveActors().size());
			out << "last: " << Scenes::LastStatus() << "\n";
		}
		out << "\n[(Auto) Reset Physics]\n";
		{
			const auto rs = Reset::Get();
			std::string evs;
			for (int i = 0; i < Reset::kEventCount; ++i) {
				if (rs.events[i].on) {
					evs += std::format("{}{} ({:.1f} s)", evs.empty() ? "" : ", ", Reset::EventName(static_cast<Reset::Event>(i)), rs.events[i].delay);
				}
			}
			out << std::format("hotkey {} | automatic {} | paused {:.0f} s | schlong too {} | guard blowout {} jitter {} stuck {}\n", rs.hotkey, rs.autoEnabled,
				Reset::PausedSecondsLeft(), rs.schlongToo, rs.guardBlowout, rs.guardJitter, rs.guardStuck);
			out << "events on: " << (evs.empty() ? "none" : evs) << "\n";
			for (auto& h : Reset::History()) {
				out << h.time << " " << h.text << "\n";
			}
		}

		out << "\n[Recent issues]\n";
		for (auto& e : Log::Recent()) {
			out << e.time << " " << e.code << " " << e.message << "\n";
		}
		NBCPP_TRY_END("Diag::WriteDiagnose")
		const auto path = kRootDir / "Diagnose.txt";
		std::string err;
		if (!Util::IsOursOrMissing(path, kMarker)) {
			return "Diagnose.txt exists and is not from NBCPP.";
		}
		if (!Util::WriteTextAtomic(path, out.str(), err)) {
			return "Could not write Diagnose.txt: " + err;
		}
		return "Written: Data\\SKSE\\Plugins\\NBCPP\\Diagnose.txt (MO2: Overwrite) - send it when asking for help.";
	}
}
