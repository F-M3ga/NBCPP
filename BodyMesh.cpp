#include "BodyMesh.h"

#include <cstring>

namespace NBCPP::BodyMesh
{
	namespace
	{
		class Reader
		{
		public:
			Reader(const std::vector<std::uint8_t>& a_b, std::size_t a_pos = 0) :
				b(a_b), p(a_pos) {}

			bool ok{ true };

			bool Need(std::size_t n)
			{
				if (!ok || p + n > b.size() || p + n < p) {
					ok = false;
					return false;
				}
				return true;
			}
			template <class T>
			T Get()
			{
				T v{};
				if (Need(sizeof(T))) {
					std::memcpy(&v, b.data() + p, sizeof(T));
					p += sizeof(T);
				}
				return v;
			}
			std::string Str(std::size_t n)
			{
				std::string s;
				if (Need(n)) {
					s.assign(reinterpret_cast<const char*>(b.data() + p), n);
					p += n;
				}
				return s;
			}
			void Skip(std::size_t n)
			{
				if (Need(n)) {
					p += n;
				}
			}
			std::size_t pos() const { return p; }
			void Seek(std::size_t a_pos)
			{
				if (a_pos > b.size()) {
					ok = false;
				} else {
					p = a_pos;
				}
			}

		private:
			const std::vector<std::uint8_t>& b;
			std::size_t p;
		};

		float Half(std::uint16_t h)
		{
			const std::uint32_t sign = (h >> 15) & 1, exp = (h >> 10) & 0x1F, mant = h & 0x3FF;
			float v;
			if (exp == 0) {
				v = std::ldexp(static_cast<float>(mant), -24);
			} else if (exp == 31) {
				v = 0.0f;  // inf / nan never belong in a mesh
			} else {
				v = std::ldexp(static_cast<float>(mant | 0x400), static_cast<int>(exp) - 25);
			}
			return sign ? -v : v;
		}

		std::string Lower(std::string s)
		{
			for (auto& c : s) {
				c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
			}
			return s;
		}

		bool Contains(const std::string& a_lowerHay, const char* a_needle)
		{
			return a_lowerHay.find(a_needle) != std::string::npos;
		}

		// Vertex position from a BSVertexData record (full precision or half precision).
		bool DecodePositions(const std::vector<std::uint8_t>& a_b, std::size_t a_off, std::uint32_t a_dataSize, std::uint32_t a_vertexSize,
			std::uint64_t a_desc, std::vector<Vec3>& a_out)
		{
			const std::uint64_t flags = a_desc >> 44;
			if (a_vertexSize == 0 || (flags & 0x1) == 0 || a_off + a_dataSize > a_b.size()) {
				return false;
			}
			const bool full = (flags & 0x400) != 0;
			if (a_vertexSize < (full ? 12u : 6u)) {
				return false;
			}
			const std::uint32_t count = a_dataSize / a_vertexSize;
			a_out.resize(count);
			for (std::uint32_t i = 0; i < count; ++i) {
				const auto* v = a_b.data() + a_off + static_cast<std::size_t>(i) * a_vertexSize;
				if (full) {
					std::memcpy(&a_out[i], v, 12);
				} else {
					std::uint16_t h[3];
					std::memcpy(h, v, 6);
					a_out[i] = { Half(h[0]), Half(h[1]), Half(h[2]) };
				}
				if (!std::isfinite(a_out[i].x) || !std::isfinite(a_out[i].y) || !std::isfinite(a_out[i].z)) {
					a_out[i] = {};
				}
			}
			return true;
		}

		float Percentile(std::vector<float>& a_values, float a_fraction)
		{
			if (a_values.empty()) {
				return 0.0f;
			}
			const std::size_t n = a_values.size();
			const float pos = a_fraction * static_cast<float>(n - 1);
			const std::size_t lo = static_cast<std::size_t>(pos);
			std::nth_element(a_values.begin(), a_values.begin() + lo, a_values.end());
			const float a = a_values[lo];
			if (lo + 1 >= n) {
				return a;
			}
			const float b = *std::min_element(a_values.begin() + lo + 1, a_values.end());
			return a + (b - a) * (pos - static_cast<float>(lo));
		}

		float Span(std::vector<float>& a_values)
		{
			const float hi = Percentile(a_values, 0.9f);
			const float lo = Percentile(a_values, 0.1f);
			return std::max(0.0f, hi - lo);
		}
	}

	const char* ZoneName(int a_zone)
	{
		static const char* names[] = { "Breasts", "Butt", "Belly", "Thighs" };
		return a_zone >= 0 && a_zone < kZoneCount ? names[a_zone] : "?";
	}

	int ZoneOfBone(const std::string& a_bone)
	{
		const auto l = Lower(a_bone);
		if (Contains(l, "breast") || l.starts_with("soft_l") || l.starts_with("soft_r") || Contains(l, "smpbrs")) {
			return kBreasts;
		}
		if (Contains(l, "butt") || Contains(l, "glute")) {
			return kButt;
		}
		if (Contains(l, "belly") || Contains(l, "abdomen")) {
			return kBelly;
		}
		if (Contains(l, "thigh")) {
			return kThighs;
		}
		return -1;
	}

	Nif ReadNif(const std::vector<std::uint8_t>& a_bytes)
	{
		Nif out;
		const auto nl = std::find(a_bytes.begin(), a_bytes.end(), static_cast<std::uint8_t>('\n'));
		if (a_bytes.size() < 64 || nl == a_bytes.end() || std::distance(a_bytes.begin(), nl) > 128) {
			out.error = "not a nif file";
			return out;
		}
		const std::string header(a_bytes.begin(), nl);
		if (header.find("Gamebryo File Format") == std::string::npos) {
			out.error = "not a Gamebryo nif";
			return out;
		}
		Reader r(a_bytes, static_cast<std::size_t>(std::distance(a_bytes.begin(), nl)) + 1);
		const auto version = r.Get<std::uint32_t>();
		r.Get<std::uint8_t>();  // endian
		r.Get<std::uint32_t>();  // user version
		const auto numBlocks = r.Get<std::uint32_t>();
		const auto bsver = r.Get<std::uint32_t>();
		if (version != 0x14020007 || bsver < 83 || numBlocks == 0 || numBlocks > 200000) {
			out.error = std::format("unsupported nif version {:08X}/{} (Skyrim SE nifs only)", version, bsver);
			return out;
		}
		for (int i = 0; i < 3; ++i) {
			r.Skip(r.Get<std::uint8_t>());
		}
		if (bsver >= 130) {
			out.error = "Fallout 4 / newer nif - not supported";
			return out;
		}
		const auto numTypes = r.Get<std::uint16_t>();
		std::vector<std::string> types(numTypes);
		for (auto& t : types) {
			const auto len = r.Get<std::uint32_t>();
			if (len > 256) {
				r.ok = false;
				break;
			}
			t = r.Str(len);
		}
		std::vector<std::string> btype(numBlocks);
		for (auto& t : btype) {
			const std::size_t idx = r.Get<std::uint16_t>() & 0x7FFFu;
			t = idx < types.size() ? types[idx] : std::string{};
		}
		std::vector<std::uint32_t> bsize(numBlocks);
		for (auto& s : bsize) {
			s = r.Get<std::uint32_t>();
		}
		const auto numStrings = r.Get<std::uint32_t>();
		r.Get<std::uint32_t>();
		if (numStrings > 1000000) {
			r.ok = false;
		}
		std::vector<std::string> strings(r.ok ? numStrings : 0);
		for (auto& s : strings) {
			const auto len = r.Get<std::uint32_t>();
			if (len > 4096) {
				r.ok = false;
				break;
			}
			s = r.Str(len);
		}
		const auto groups = r.Get<std::uint32_t>();
		r.Skip(static_cast<std::size_t>(groups) * 4);
		if (!r.ok) {
			out.error = "nif header is damaged";
			return out;
		}
		std::vector<std::size_t> offs(numBlocks);
		std::size_t p = r.pos();
		for (std::uint32_t i = 0; i < numBlocks; ++i) {
			offs[i] = p;
			p += bsize[i];
		}
		if (p > a_bytes.size()) {
			out.error = "nif is cut off";
			return out;
		}
		auto str = [&](std::int32_t i) { return i >= 0 && static_cast<std::size_t>(i) < strings.size() ? strings[static_cast<std::size_t>(i)] : std::string{}; };
		auto nameOfBlock = [&](std::int32_t blk) {
			if (blk < 0 || static_cast<std::uint32_t>(blk) >= numBlocks) {
				return std::string{};
			}
			Reader b(a_bytes, offs[static_cast<std::size_t>(blk)]);
			return str(b.Get<std::int32_t>());
		};

		for (std::uint32_t bi = 0; bi < numBlocks; ++bi) {
			const auto& t = btype[bi];
			if (t == "NiStringExtraData") {
				Reader b(a_bytes, offs[bi]);
				const auto name = str(b.Get<std::int32_t>());
				const auto data = str(b.Get<std::int32_t>());
				if (b.ok && Lower(name) == "bodytri") {
					out.bodyTri = data;
				}
				continue;
			}
			if (t != "BSTriShape" && t != "BSSubIndexTriShape" && t != "BSDynamicTriShape") {
				continue;
			}
			Reader s(a_bytes, offs[bi]);
			Shape shape;
			shape.name = str(s.Get<std::int32_t>());
			s.Skip(static_cast<std::size_t>(s.Get<std::uint32_t>()) * 4);  // extra data refs
			s.Get<std::int32_t>();  // controller
			s.Get<std::uint32_t>();  // flags
			s.Skip(13 * 4);  // translation, rotation, scale
			s.Get<std::int32_t>();  // collision
			s.Skip(16);  // bounding sphere
			const auto skinRef = s.Get<std::int32_t>();
			s.Get<std::int32_t>();  // shader
			s.Get<std::int32_t>();  // alpha
			const auto desc = s.Get<std::uint64_t>();
			s.Get<std::uint16_t>();  // triangles (SSE: ushort)
			const auto numVerts = s.Get<std::uint16_t>();
			const auto dataSize = s.Get<std::uint32_t>();
			if (!s.ok) {
				continue;
			}
			std::vector<Vec3> shapeVerts;
			if (dataSize > 0 && numVerts > 0) {
				DecodePositions(a_bytes, s.pos(), dataSize, dataSize / numVerts, desc, shapeVerts);
			}
			if (skinRef < 0 || static_cast<std::uint32_t>(skinRef) >= numBlocks) {
				continue;  // not skinned: no bone weights, useless for zones
			}
			Reader k(a_bytes, offs[static_cast<std::size_t>(skinRef)]);
			const auto dataRef = k.Get<std::int32_t>();  // skin data
			const auto partRef = k.Get<std::int32_t>();
			k.Get<std::int32_t>();  // skeleton root
			const auto numBones = k.Get<std::uint32_t>();
			if (!k.ok || numBones > 1024) {
				continue;
			}
			for (std::uint32_t i = 0; i < numBones; ++i) {
				shape.bones.push_back(nameOfBlock(k.Get<std::int32_t>()));
			}
			if (!k.ok || partRef < 0 || static_cast<std::uint32_t>(partRef) >= numBlocks || btype[static_cast<std::size_t>(partRef)] != "NiSkinPartition") {
				continue;
			}
			shape.boneXf.assign(shape.bones.size(), Xf{});
			if (dataRef >= 0 && static_cast<std::uint32_t>(dataRef) < numBlocks && btype[static_cast<std::size_t>(dataRef)] == "NiSkinData") {
				// NiSkinData: overall transform, bone count, has-weights flag, then per bone transform + bound (+ weights)
				Reader d(a_bytes, offs[static_cast<std::size_t>(dataRef)]);
				auto readXf = [&d]() {
					Xf x;
					for (auto& v : x.r) {
						v = d.Get<float>();
					}
					x.t = { d.Get<float>(), d.Get<float>(), d.Get<float>() };
					x.s = d.Get<float>();
					bool finite = std::isfinite(x.t.x) && std::isfinite(x.t.y) && std::isfinite(x.t.z) && std::isfinite(x.s) && x.s > 1e-4f && x.s < 1e4f;
					for (auto v : x.r) {
						finite = finite && std::isfinite(v) && std::fabs(v) <= 1.01f;
					}
					x.valid = finite && d.ok;
					return x;
				};
				readXf();  // overall skin transform (identity for bodies)
				const auto dataBones = d.Get<std::uint32_t>();
				const auto hasWeights = d.Get<std::uint8_t>();
				if (d.ok && dataBones == shape.bones.size()) {
					for (std::uint32_t i = 0; i < dataBones && d.ok; ++i) {
						shape.boneXf[i] = readXf();
						d.Skip(16);  // bounding sphere
						const auto nvw = d.Get<std::uint16_t>();
						if (hasWeights) {
							d.Skip(static_cast<std::size_t>(nvw) * 6);
						}
					}
					if (!d.ok) {
						shape.boneXf.assign(shape.bones.size(), Xf{});
					}
				}
			}
			std::vector<int> boneZone(shape.bones.size());
			for (std::size_t i = 0; i < shape.bones.size(); ++i) {
				boneZone[i] = ZoneOfBone(shape.bones[i]);
			}
			Reader pr(a_bytes, offs[static_cast<std::size_t>(partRef)]);
			const auto numParts = pr.Get<std::uint32_t>();
			const auto pDataSize = pr.Get<std::uint32_t>();
			const auto pVertSize = pr.Get<std::uint32_t>();
			const auto pDesc = pr.Get<std::uint64_t>();
			if (!pr.ok || numParts > 4096) {
				continue;
			}
			std::vector<Vec3> partVerts;
			if (pDataSize > 0) {
				DecodePositions(a_bytes, pr.pos(), pDataSize, pVertSize, pDesc, partVerts);
			}
			pr.Skip(pDataSize);
			shape.verts = !shapeVerts.empty() ? std::move(shapeVerts) : std::move(partVerts);
			if (shape.verts.empty()) {
				continue;
			}
			shape.zoneWeight.assign(shape.verts.size(), { 0, 0, 0, 0 });
			shape.vertexBones.assign(shape.verts.size(), VertexBones{});
			for (std::uint32_t part = 0; part < numParts && pr.ok; ++part) {
				const auto nv = pr.Get<std::uint16_t>();
				const auto nt = pr.Get<std::uint16_t>();
				const auto npb = pr.Get<std::uint16_t>();
				const auto ns = pr.Get<std::uint16_t>();
				const auto nw = pr.Get<std::uint16_t>();
				if (nw > 16) {
					pr.ok = false;
					break;
				}
				std::vector<std::uint16_t> pb(npb);
				for (auto& v : pb) {
					v = pr.Get<std::uint16_t>();
				}
				std::vector<std::uint16_t> vmap(nv);
				if (pr.Get<std::uint8_t>()) {
					for (auto& v : vmap) {
						v = pr.Get<std::uint16_t>();
					}
				} else {
					for (std::uint16_t i = 0; i < nv; ++i) {
						vmap[i] = i;
					}
				}
				std::vector<float> ws;
				if (pr.Get<std::uint8_t>()) {
					ws.resize(static_cast<std::size_t>(nv) * nw);
					for (auto& w : ws) {
						w = pr.Get<float>();
					}
				}
				std::vector<std::uint16_t> stripLen(ns);
				for (auto& v : stripLen) {
					v = pr.Get<std::uint16_t>();
				}
				if (pr.Get<std::uint8_t>()) {
					if (ns) {
						for (auto l : stripLen) {
							pr.Skip(static_cast<std::size_t>(l) * 2);
						}
					} else {
						pr.Skip(static_cast<std::size_t>(nt) * 6);
					}
				}
				std::vector<std::uint8_t> bix;
				if (pr.Get<std::uint8_t>()) {
					bix.resize(static_cast<std::size_t>(nv) * nw);
					for (auto& v : bix) {
						v = pr.Get<std::uint8_t>();
					}
				}
				pr.Get<std::uint8_t>();  // lod level
				pr.Get<std::uint8_t>();  // global vb
				pr.Get<std::uint64_t>();  // vertex desc
				pr.Skip(static_cast<std::size_t>(nt) * 6);
				if (!pr.ok || ws.empty() || bix.empty()) {
					continue;
				}
				for (std::uint16_t v = 0; v < nv; ++v) {
					const auto gv = vmap[v];
					if (gv >= shape.zoneWeight.size()) {
						continue;
					}
					for (std::uint16_t k2 = 0; k2 < nw; ++k2) {
						const float w = ws[static_cast<std::size_t>(v) * nw + k2];
						const auto local = bix[static_cast<std::size_t>(v) * nw + k2];
						if (w <= 0.0f || local >= pb.size() || pb[local] >= boneZone.size()) {
							continue;
						}
						const int z = boneZone[pb[local]];
						if (z >= 0) {
							shape.zoneWeight[gv][static_cast<std::size_t>(z)] += w;
						}
						// keep the 4 strongest influences
						auto& vb = shape.vertexBones[gv];
						std::size_t slot = 0;
						for (std::size_t q = 1; q < 4; ++q) {
							if (vb.w[q] < vb.w[slot]) {
								slot = q;
							}
						}
						if (w > vb.w[slot]) {
							vb.w[slot] = w;
							vb.bone[slot] = pb[local];
						}
					}
				}
			}
			out.shapes.push_back(std::move(shape));
		}
		if (out.shapes.empty()) {
			out.error = "no skinned shape found";
		}
		return out;
	}

	Tri ReadTri(const std::vector<std::uint8_t>& a_bytes)
	{
		Tri out;
		Reader r(a_bytes);
		if (r.Str(4) != "PIRT") {
			out.error = "not a BodySlide tri file";
			return out;
		}
		const auto shapeCount = r.Get<std::uint16_t>();
		for (std::uint16_t i = 0; i < shapeCount && r.ok; ++i) {
			const auto shapeName = r.Str(r.Get<std::uint8_t>());
			const auto morphCount = r.Get<std::uint16_t>();
			auto& morphs = out.shapes[shapeName];
			for (std::uint16_t j = 0; j < morphCount && r.ok; ++j) {
				const auto morphName = Lower(r.Str(r.Get<std::uint8_t>()));
				const auto mult = r.Get<float>();
				const auto count = r.Get<std::uint16_t>();
				Morph m;
				m.offsets.reserve(count);
				for (std::uint16_t k = 0; k < count && r.ok; ++k) {
					const auto id = r.Get<std::uint16_t>();
					const auto x = r.Get<std::int16_t>();
					const auto y = r.Get<std::int16_t>();
					const auto z = r.Get<std::int16_t>();
					m.offsets.push_back({ id, { x * mult, y * mult, z * mult } });
				}
				if (std::isfinite(mult)) {
					morphs[morphName] = std::move(m);
				}
			}
		}
		if (!r.ok) {
			out.error = "tri file is cut off";
		}
		return out;
	}

	const Shape* BodyShape(const Nif& a_nif)
	{
		const Shape* best = nullptr;
		std::size_t bestCount = 0;
		for (auto& s : a_nif.shapes) {
			std::size_t c = 0;
			for (auto& zw : s.zoneWeight) {
				if (zw[0] + zw[1] + zw[2] + zw[3] > 0.1f) {
					++c;
				}
			}
			if (c > bestCount) {
				bestCount = c;
				best = &s;
			}
		}
		return best;
	}

	Sizes Measure(const Shape& a_low, const Shape* a_high, float a_weight, const std::map<std::string, Morph>* a_morphs,
		const std::map<std::string, float>& a_morphValues, float a_zoneThreshold)
	{
		Sizes out;
		const auto n = a_low.verts.size();
		if (n == 0 || a_low.zoneWeight.size() != n) {
			return out;
		}
		const auto pts = Positions(a_low, a_high, a_weight, a_morphs, a_morphValues);
		for (int z = 0; z < kZoneCount; ++z) {
			// split by side (x sign) for paired zones, the belly is one piece
			const bool paired = z != kBelly;
			float sum = 0.0f;
			int parts = 0;
			int total = 0;
			for (int side = 0; side < (paired ? 2 : 1); ++side) {
				std::vector<float> xs, ys, zs;
				for (std::size_t i = 0; i < n; ++i) {
					if (a_low.zoneWeight[i][static_cast<std::size_t>(z)] < a_zoneThreshold) {
						continue;
					}
					if (paired && ((side == 0) != (pts[i].x < 0.0f))) {
						continue;
					}
					xs.push_back(pts[i].x);
					ys.push_back(pts[i].y);
					zs.push_back(pts[i].z);
				}
				if (xs.size() < 12) {
					continue;
				}
				total += static_cast<int>(xs.size());
				const float vol = Span(xs) * Span(ys) * Span(zs);
				if (vol > 0.0f && std::isfinite(vol)) {
					sum += std::cbrt(vol);
					++parts;
				}
			}
			if (parts > 0) {
				out.size[static_cast<std::size_t>(z)] = sum / static_cast<float>(parts);
				out.verts[static_cast<std::size_t>(z)] = total;
			}
		}
		return out;
	}

	std::vector<Vec3> Positions(const Shape& a_low, const Shape* a_high, float a_weight, const std::map<std::string, Morph>* a_morphs,
		const std::map<std::string, float>& a_morphValues)
	{
		const auto n = a_low.verts.size();
		const bool blend = a_high && a_high->verts.size() == n;
		const float w = std::clamp(a_weight, 0.0f, 1.0f);
		std::vector<Vec3> pts(n);
		for (std::size_t i = 0; i < n; ++i) {
			pts[i] = a_low.verts[i];
			if (blend) {
				const auto& h = a_high->verts[i];
				pts[i].x += w * (h.x - pts[i].x);
				pts[i].y += w * (h.y - pts[i].y);
				pts[i].z += w * (h.z - pts[i].z);
			}
		}
		if (a_morphs) {
			for (auto& [name, value] : a_morphValues) {
				if (value == 0.0f || !std::isfinite(value)) {
					continue;
				}
				auto it = a_morphs->find(name);
				if (it == a_morphs->end()) {
					continue;
				}
				for (auto& [idx, off] : it->second.offsets) {
					if (idx < n) {
						pts[idx].x += value * off.x;
						pts[idx].y += value * off.y;
						pts[idx].z += value * off.z;
					}
				}
			}
		}
		return pts;
	}

	std::map<std::string, BoneFit> FitBones(const Shape& a_shape, const std::vector<Vec3>& a_points, float a_minWeight)
	{
		std::map<std::string, BoneFit> out;
		const auto nb = a_shape.bones.size();
		if (a_shape.boneXf.size() != nb || a_shape.vertexBones.size() != a_points.size()) {
			return out;
		}
		struct Acc
		{
			double sw{ 0 }, x{ 0 }, y{ 0 }, z{ 0 };
			std::vector<std::pair<Vec3, float>> pts;
		};
		std::vector<Acc> acc(nb);
		for (std::size_t i = 0; i < a_points.size(); ++i) {
			const auto& vb = a_shape.vertexBones[i];
			for (std::size_t q = 0; q < 4; ++q) {
				const auto b = vb.bone[q];
				const float w = vb.w[q];
				if (w < a_minWeight || b >= nb || !a_shape.boneXf[b].valid) {
					continue;
				}
				const auto p = a_shape.boneXf[b].Apply(a_points[i]);
				auto& a = acc[b];
				a.sw += w;
				a.x += w * p.x;
				a.y += w * p.y;
				a.z += w * p.z;
				a.pts.push_back({ p, w });
			}
		}
		for (std::size_t b = 0; b < nb; ++b) {
			auto& a = acc[b];
			if (a.pts.size() < 12 || a.sw <= 0.0) {
				continue;
			}
			BoneFit f;
			f.center = { static_cast<float>(a.x / a.sw), static_cast<float>(a.y / a.sw), static_cast<float>(a.z / a.sw) };
			double ss = 0.0;
			for (auto& [p, w] : a.pts) {
				const double dx = p.x - f.center.x, dy = p.y - f.center.y, dz = p.z - f.center.z;
				ss += w * (dx * dx + dy * dy + dz * dz);
			}
			f.spread = static_cast<float>(std::sqrt(ss / a.sw));
			f.verts = static_cast<int>(a.pts.size());
			if (!std::isfinite(f.spread) || f.spread <= 1e-4f) {
				continue;
			}
			out[Lower(a_shape.bones[b])] = f;
		}
		return out;
	}

	NodeAdapt Adapt(const BoneFit& a_body, const BoneFit& a_ref, float a_minK, float a_maxK)
	{
		NodeAdapt n;
		if (a_body.spread <= 0.0f || a_ref.spread <= 0.0f) {
			return n;
		}
		n.k = std::clamp(a_body.spread / a_ref.spread, a_minK, a_maxK);
		// the centre may move at most 1.5x the reference spread (protects against odd meshes)
		Vec3 d{ a_body.center.x - a_ref.center.x, a_body.center.y - a_ref.center.y, a_body.center.z - a_ref.center.z };
		const float len = std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
		const float maxLen = 1.5f * a_ref.spread;
		if (len > maxLen && len > 0.0f) {
			d = { d.x * maxLen / len, d.y * maxLen / len, d.z * maxLen / len };
		}
		// p' = c_body + (p - c_ref) * k  =  p * k + (c_body - c_ref * k)
		const Vec3 cb{ a_ref.center.x + d.x, a_ref.center.y + d.y, a_ref.center.z + d.z };
		n.shift = { cb.x - a_ref.center.x * n.k, cb.y - a_ref.center.y * n.k, cb.z - a_ref.center.z * n.k };
		return n;
	}

	bool ReadFile(const std::filesystem::path& a_path, std::vector<std::uint8_t>& a_out, std::size_t a_maxBytes)
	{
		std::error_code ec;
		const auto size = std::filesystem::file_size(a_path, ec);
		if (ec || size == 0 || size > a_maxBytes) {
			return false;
		}
		std::ifstream f(a_path, std::ios::binary);
		if (!f) {
			return false;
		}
		a_out.resize(static_cast<std::size_t>(size));
		f.read(reinterpret_cast<char*>(a_out.data()), static_cast<std::streamsize>(size));
		return static_cast<std::size_t>(f.gcount()) == size;
	}
}
