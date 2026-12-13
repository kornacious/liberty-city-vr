#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <queue>
#include <unordered_map>
#include <vector>

namespace MeshOptimize
{

// ---------------------------------------------------------------------------
// Post-transform vertex cache analysis & Tom Forsyth linear-time optimizer
// ---------------------------------------------------------------------------

constexpr uint32_t kDefaultCacheSize = 32;

inline double ComputeAcmr(const uint16_t *indices, uint32_t indexCount,
                          uint32_t cacheSize = kDefaultCacheSize)
{
	if(!indices || indexCount < 3 || (indexCount % 3) != 0 || cacheSize == 0)
		return 0.0;
	const uint32_t numTris = indexCount / 3;
	std::vector<uint32_t> cache(cacheSize, UINT32_MAX);
	uint32_t misses = 0;
	for(uint32_t i = 0; i < indexCount; ++i){
		const uint32_t v = indices[i];
		bool hit = false;
		for(uint32_t c = 0; c < cacheSize; ++c){
			if(cache[c] == v){
				hit = true;
				break;
			}
		}
		if(!hit){
			++misses;
			for(uint32_t c = cacheSize - 1; c > 0; --c)
				cache[c] = cache[c - 1];
			cache[0] = v;
		}
	}
	return double(misses) / double(numTris);
}

inline float ForsythVertexScore(int32_t cachePos, uint32_t activeTris)
{
	if(activeTris == 0)
		return -1.0f;
	float score = 0.0f;
	if(cachePos < 0){
		// Not in LRU cache
	}else if(cachePos < 3){
		// Last-triangle bonus avoids thrashing the most recent vertices
		score = 0.75f;
	}else if(cachePos < int32_t(kDefaultCacheSize)){
		const float scaler = 1.0f / float(kDefaultCacheSize - 3);
		const float s = 1.0f - float(cachePos - 3) * scaler;
		score = std::pow(s, 1.5f);
	}
	// Valence boost prefers low-degree vertices so boundaries finish cleanly
	score += 2.0f * std::pow(float(activeTris), -0.5f);
	return score;
}

// Reorders triangle indices in-place to maximize post-transform vertex cache
// reuse (32-entry LRU model). Preserves exact triangle multiset and winding.
inline bool OptimizeVertexCacheForsyth(uint16_t *indices, uint32_t indexCount,
                                       uint32_t vertexCount)
{
	if(!indices || indexCount < 6 || (indexCount % 3) != 0 || vertexCount == 0)
		return false;
	const uint32_t numTris = indexCount / 3;
	for(uint32_t i = 0; i < indexCount; ++i){
		if(indices[i] >= vertexCount)
			return false;
	}

	std::vector<uint32_t> vertTriCount(vertexCount, 0);
	for(uint32_t i = 0; i < indexCount; ++i)
		++vertTriCount[indices[i]];

	std::vector<uint32_t> vertOffsets(vertexCount + 1, 0);
	for(uint32_t v = 0; v < vertexCount; ++v)
		vertOffsets[v + 1] = vertOffsets[v] + vertTriCount[v];

	std::vector<uint32_t> vertTris(indexCount);
	std::vector<uint32_t> cursor(vertOffsets.begin(), vertOffsets.end());
	for(uint32_t t = 0; t < numTris; ++t){
		vertTris[cursor[indices[t * 3 + 0]]++] = t;
		vertTris[cursor[indices[t * 3 + 1]]++] = t;
		vertTris[cursor[indices[t * 3 + 2]]++] = t;
	}

	std::vector<int8_t> vertCachePos(vertexCount, -1);
	std::vector<uint32_t> vertRemaining = vertTriCount;
	std::vector<float> vertScore(vertexCount, -1.0f);
	for(uint32_t v = 0; v < vertexCount; ++v)
		vertScore[v] = ForsythVertexScore(-1, vertRemaining[v]);

	std::vector<uint8_t> triAdded(numTris, 0);
	std::vector<float> triScore(numTris, 0.0f);
	uint32_t bestTri = 0;
	float bestScore = -1.0f;
	for(uint32_t t = 0; t < numTris; ++t){
		const float s = vertScore[indices[t * 3 + 0]] +
		                vertScore[indices[t * 3 + 1]] +
		                vertScore[indices[t * 3 + 2]];
		triScore[t] = s;
		if(s > bestScore){
			bestScore = s;
			bestTri = t;
		}
	}

	std::vector<uint16_t> outIndices;
	outIndices.reserve(indexCount);

	uint32_t cache[kDefaultCacheSize + 3];
	uint32_t cacheCount = 0;
	uint32_t scanCursor = 0;

	for(uint32_t emitted = 0; emitted < numTris; ++emitted){
		if(bestTri >= numTris || triAdded[bestTri]){
			bestTri = UINT32_MAX;
			bestScore = -1.0f;
			while(scanCursor < numTris && triAdded[scanCursor])
				++scanCursor;
			for(uint32_t t = scanCursor; t < numTris; ++t){
				if(!triAdded[t] && triScore[t] > bestScore){
					bestScore = triScore[t];
					bestTri = t;
					break;
				}
			}
			if(bestTri == UINT32_MAX)
				break;
		}

		triAdded[bestTri] = 1;
		const uint16_t triVerts[3] = {
			indices[bestTri * 3 + 0],
			indices[bestTri * 3 + 1],
			indices[bestTri * 3 + 2]
		};
		outIndices.push_back(triVerts[0]);
		outIndices.push_back(triVerts[1]);
		outIndices.push_back(triVerts[2]);

		// Move emitted triangle vertices to the front of the LRU cache
		for(int k = 0; k < 3; ++k){
			const uint32_t v = triVerts[k];
			if(vertRemaining[v] > 0)
				--vertRemaining[v];
			int32_t pos = vertCachePos[v];
			if(pos < 0){
				pos = int32_t(cacheCount);
				if(cacheCount < kDefaultCacheSize + 3)
					++cacheCount;
			}
			for(int32_t j = pos; j > 0; --j)
				cache[j] = cache[j - 1];
			cache[0] = v;
			for(uint32_t j = 0; j < cacheCount; ++j)
				vertCachePos[cache[j]] = int8_t(j);
		}

		// Update scores for all vertices still in or just evicted from the cache
		uint32_t nextBestTri = UINT32_MAX;
		float nextBestScore = -1.0f;
		for(uint32_t j = 0; j < cacheCount; ++j){
			const uint32_t v = cache[j];
			const int32_t pos = (j < kDefaultCacheSize) ? int32_t(j) : -1;
			vertCachePos[v] = int8_t(pos);
			const float oldScore = vertScore[v];
			const float newScore = ForsythVertexScore(pos, vertRemaining[v]);
			const float delta = newScore - oldScore;
			vertScore[v] = newScore;

			const uint32_t start = vertOffsets[v];
			const uint32_t end = vertOffsets[v + 1];
			for(uint32_t p = start; p < end; ++p){
				const uint32_t t = vertTris[p];
				if(triAdded[t])
					continue;
				triScore[t] += delta;
				if(triScore[t] > nextBestScore){
					nextBestScore = triScore[t];
					nextBestTri = t;
				}
			}
		}
		if(cacheCount > kDefaultCacheSize)
			cacheCount = kDefaultCacheSize;

		bestTri = nextBestTri;
		bestScore = nextBestScore;
	}

	if(outIndices.size() != indexCount)
		return false;
	std::memcpy(indices, outIndices.data(), indexCount * sizeof(uint16_t));
	return true;
}

// ---------------------------------------------------------------------------
// Boundary- & UV-seam-preserving Quadric Error Metric (QEM) mesh simplifier
// ---------------------------------------------------------------------------

struct SimplifyInput
{
	const float *positions = nullptr;
	uint32_t posStrideFloats = 3;
	const float *uvs = nullptr;
	uint32_t uvStrideFloats = 2;
	uint32_t vertexCount = 0;
};

namespace detail
{

struct Quadric
{
	double a00 = 0, a01 = 0, a02 = 0, a03 = 0;
	double a11 = 0, a12 = 0, a13 = 0;
	double a22 = 0, a23 = 0;
	double a33 = 0;

	void AddPlane(double a, double b, double c, double d, double weight)
	{
		a00 += a * a * weight; a01 += a * b * weight; a02 += a * c * weight; a03 += a * d * weight;
		a11 += b * b * weight; a12 += b * c * weight; a13 += b * d * weight;
		a22 += c * c * weight; a23 += c * d * weight;
		a33 += d * d * weight;
	}

	void Add(const Quadric &o)
	{
		a00 += o.a00; a01 += o.a01; a02 += o.a02; a03 += o.a03;
		a11 += o.a11; a12 += o.a12; a13 += o.a13;
		a22 += o.a22; a23 += o.a23;
		a33 += o.a33;
	}

	double Evaluate(double x, double y, double z) const
	{
		const double e =
			a00 * x * x + 2.0 * a01 * x * y + 2.0 * a02 * x * z + 2.0 * a03 * x +
			a11 * y * y + 2.0 * a12 * y * z + 2.0 * a13 * y +
			a22 * z * z + 2.0 * a23 * z +
			a33;
		return e > 0.0 ? e : 0.0;
	}
};

inline uint64_t PackEdgeKey(uint32_t u, uint32_t v)
{
	return (uint64_t(u) << 32) | uint64_t(v);
}

inline uint64_t PackPosBucket(float x, float y, float z)
{
	// Quantize to 0.5 mm grid to detect co-located UV/normal seam splits
	const int64_t qx = int64_t(std::llround(double(x) * 2000.0));
	const int64_t qy = int64_t(std::llround(double(y) * 2000.0));
	const int64_t qz = int64_t(std::llround(double(z) * 2000.0));
	uint64_t h = uint64_t(qx) * 73856093ULL;
	h ^= uint64_t(qy) * 19349663ULL;
	h ^= uint64_t(qz) * 83492791ULL;
	return h;
}

} // namespace detail

// Simplifies an indexed triangle list toward targetIndexCount without allocating
// any new vertices (collapsing unlocked vertices into existing endpoints), while
// locking open mesh boundaries and UV seam splits so buildings/props never crack.
inline bool SimplifyIndexedMeshQem(const SimplifyInput &input,
                                   const uint16_t *indices,
                                   uint32_t indexCount,
                                   uint32_t targetIndexCount,
                                   float maxErrorSq,
                                   std::vector<uint16_t> &outIndices)
{
	outIndices.clear();
	if(!input.positions || input.posStrideFloats < 3 || input.vertexCount == 0 ||
	   !indices || indexCount < 12 || (indexCount % 3) != 0 ||
	   targetIndexCount >= indexCount)
		return false;

	const uint32_t V = input.vertexCount;
	const uint32_t T = indexCount / 3;
	for(uint32_t i = 0; i < indexCount; ++i){
		if(indices[i] >= V)
			return false;
	}

	auto posAt = [&](uint32_t v) -> const float * {
		return input.positions + size_t(v) * input.posStrideFloats;
	};
	auto uvAt = [&](uint32_t v) -> const float * {
		return input.uvs ? (input.uvs + size_t(v) * input.uvStrideFloats) : nullptr;
	};

	// 1. Identify locked vertices (boundary edges + UV seam splits + non-finite positions)
	std::vector<uint8_t> locked(V, 0);
	std::unordered_map<uint64_t, uint32_t> directedEdges;
	directedEdges.reserve(size_t(T) * 3);
	for(uint32_t t = 0; t < T; ++t){
		const uint32_t a = indices[t * 3 + 0];
		const uint32_t b = indices[t * 3 + 1];
		const uint32_t c = indices[t * 3 + 2];
		if(a == b || b == c || a == c) continue;
		++directedEdges[detail::PackEdgeKey(a, b)];
		++directedEdges[detail::PackEdgeKey(b, c)];
		++directedEdges[detail::PackEdgeKey(c, a)];
	}
	for(const auto &kv : directedEdges){
		const uint32_t u = uint32_t(kv.first >> 32);
		const uint32_t v = uint32_t(kv.first & 0xFFFFFFFFu);
		const auto rev = directedEdges.find(detail::PackEdgeKey(v, u));
		if(rev == directedEdges.end() || kv.second != 1 || rev->second != 1){
			locked[u] = 1;
			locked[v] = 1;
		}
	}

	// Lock co-located vertices that have distinct UVs (UV seams) or non-finite coords
	std::unordered_map<uint64_t, uint32_t> posOwners;
	posOwners.reserve(V);
	for(uint32_t v = 0; v < V; ++v){
		const float *p = posAt(v);
		if(!std::isfinite(p[0]) || !std::isfinite(p[1]) || !std::isfinite(p[2])){
			locked[v] = 1;
			continue;
		}
		if(input.uvs){
			const uint64_t key = detail::PackPosBucket(p[0], p[1], p[2]);
			auto it = posOwners.find(key);
			if(it == posOwners.end()){
				posOwners.emplace(key, v);
			}else{
				const uint32_t other = it->second;
				const float *op = posAt(other);
				const float dx = p[0] - op[0], dy = p[1] - op[1], dz = p[2] - op[2];
				if(dx * dx + dy * dy + dz * dz < 1e-6f){
					const float *uv0 = uvAt(v);
					const float *uv1 = uvAt(other);
					const float du = uv0[0] - uv1[0], dv = uv0[1] - uv1[1];
					if(du * du + dv * dv > 1e-5f){
						locked[v] = 1;
						locked[other] = 1;
					}
				}
			}
		}
	}

	// 2. Build triangles, vertex adjacency, and initial plane quadrics
	struct Tri
	{
		uint32_t v[3];
		float nx, ny, nz;
		uint8_t alive;
	};
	std::vector<Tri> tris(T);
	std::vector<detail::Quadric> quadrics(V);
	std::vector<std::vector<uint32_t>> vertTris(V);
	uint32_t liveTris = 0;

	for(uint32_t t = 0; t < T; ++t){
		const uint32_t a = indices[t * 3 + 0];
		const uint32_t b = indices[t * 3 + 1];
		const uint32_t c = indices[t * 3 + 2];
		if(a == b || b == c || a == c){
			tris[t].alive = 0;
			continue;
		}
		const float *pa = posAt(a), *pb = posAt(b), *pc = posAt(c);
		const double ex1 = double(pb[0]) - double(pa[0]);
		const double ey1 = double(pb[1]) - double(pa[1]);
		const double ez1 = double(pb[2]) - double(pa[2]);
		const double ex2 = double(pc[0]) - double(pa[0]);
		const double ey2 = double(pc[1]) - double(pa[1]);
		const double ez2 = double(pc[2]) - double(pa[2]);
		const double cx = ey1 * ez2 - ez1 * ey2;
		const double cy = ez1 * ex2 - ex1 * ez2;
		const double cz = ex1 * ey2 - ey1 * ex2;
		const double len = std::sqrt(cx * cx + cy * cy + cz * cz);
		if(len <= 1e-10){
			tris[t].alive = 0;
			continue;
		}
		const double nx = cx / len, ny = cy / len, nz = cz / len;
		const double d = -(nx * pa[0] + ny * pa[1] + nz * pa[2]);
		// Area-weighted plane quadric (0.5 * len is triangle area)
		const double weight = std::max(0.5 * len, 1e-6);
		quadrics[a].AddPlane(nx, ny, nz, d, weight);
		quadrics[b].AddPlane(nx, ny, nz, d, weight);
		quadrics[c].AddPlane(nx, ny, nz, d, weight);

		tris[t] = {{a, b, c}, float(nx), float(ny), float(nz), 1};
		vertTris[a].push_back(t);
		vertTris[b].push_back(t);
		vertTris[c].push_back(t);
		++liveTris;
	}

	const uint32_t targetTris = std::max<uint32_t>(1u, targetIndexCount / 3);
	if(liveTris <= targetTris)
		return false;

	// 3. Priority queue of candidate collapses (src -> dst)
	struct Candidate
	{
		double cost;
		uint32_t src;
		uint32_t dst;
		uint32_t srcVer;
		uint32_t dstVer;
		bool operator>(const Candidate &o) const { return cost > o.cost; }
	};
	std::priority_queue<Candidate, std::vector<Candidate>, std::greater<Candidate>> heap;
	std::vector<uint32_t> remap(V);
	std::vector<uint32_t> version(V, 0);
	for(uint32_t v = 0; v < V; ++v)
		remap[v] = v;

	auto findRoot = [&](uint32_t v) -> uint32_t {
		while(remap[v] != v){
			remap[v] = remap[remap[v]];
			v = remap[v];
		}
		return v;
	};

	const double maxErr = double(maxErrorSq);
	auto pushEdge = [&](uint32_t u, uint32_t v){
		u = findRoot(u);
		v = findRoot(v);
		if(u == v) return;
		if(locked[u] && locked[v]) return;

		detail::Quadric sum = quadrics[u];
		sum.Add(quadrics[v]);
		uint32_t src = u, dst = v;
		double cost = 0.0;
		if(locked[u]){
			src = v; dst = u;
			const float *p = posAt(dst);
			cost = sum.Evaluate(p[0], p[1], p[2]);
		}else if(locked[v]){
			src = u; dst = v;
			const float *p = posAt(dst);
			cost = sum.Evaluate(p[0], p[1], p[2]);
		}else{
			const float *pu = posAt(u);
			const float *pv = posAt(v);
			const double cu = sum.Evaluate(pu[0], pu[1], pu[2]);
			const double cv = sum.Evaluate(pv[0], pv[1], pv[2]);
			if(cu <= cv){
				src = v; dst = u; cost = cu;
			}else{
				src = u; dst = v; cost = cv;
			}
		}
		if(cost <= maxErr)
			heap.push({cost, src, dst, version[src], version[dst]});
	};

	// Seed unique undirected edges
	std::unordered_map<uint64_t, uint8_t> seeded;
	seeded.reserve(size_t(T) * 2);
	for(uint32_t t = 0; t < T; ++t){
		if(!tris[t].alive) continue;
		const uint32_t a = tris[t].v[0], b = tris[t].v[1], c = tris[t].v[2];
		const uint32_t edges[3][2] = {
			{std::min(a, b), std::max(a, b)},
			{std::min(b, c), std::max(b, c)},
			{std::min(c, a), std::max(c, a)}
		};
		for(int e = 0; e < 3; ++e){
			const uint64_t k = detail::PackEdgeKey(edges[e][0], edges[e][1]);
			if(seeded.emplace(k, 1).second)
				pushEdge(edges[e][0], edges[e][1]);
		}
	}

	// 4. Greedy lowest-error collapse loop
	while(liveTris > targetTris && !heap.empty()){
		const Candidate c = heap.top();
		heap.pop();
		if(c.cost > maxErr)
			break;
		const uint32_t src = findRoot(c.src);
		const uint32_t dst = findRoot(c.dst);
		if(src == dst || locked[src] ||
		   version[src] != c.srcVer || version[dst] != c.dstVer)
			continue;

		// Normal-flip & degeneracy check across all live triangles incident to src
		bool validCollapse = true;
		for(uint32_t tIdx : vertTris[src]){
			const Tri &tr = tris[tIdx];
			if(!tr.alive) continue;
			uint32_t v0 = findRoot(tr.v[0]);
			uint32_t v1 = findRoot(tr.v[1]);
			uint32_t v2 = findRoot(tr.v[2]);
			if(v0 == dst || v1 == dst || v2 == dst)
				continue; // this triangle will collapse away
			if(v0 == src) v0 = dst;
			if(v1 == src) v1 = dst;
			if(v2 == src) v2 = dst;
			if(v0 == v1 || v1 == v2 || v0 == v2){
				validCollapse = false;
				break;
			}
			const float *p0 = posAt(v0), *p1 = posAt(v1), *p2 = posAt(v2);
			const double ex1 = double(p1[0]) - double(p0[0]);
			const double ey1 = double(p1[1]) - double(p0[1]);
			const double ez1 = double(p1[2]) - double(p0[2]);
			const double ex2 = double(p2[0]) - double(p0[0]);
			const double ey2 = double(p2[1]) - double(p0[1]);
			const double ez2 = double(p2[2]) - double(p0[2]);
			const double cx = ey1 * ez2 - ez1 * ey2;
			const double cy = ez1 * ex2 - ex1 * ez2;
			const double cz = ex1 * ey2 - ey1 * ex2;
			const double len = std::sqrt(cx * cx + cy * cy + cz * cz);
			if(len <= 1e-10){
				validCollapse = false;
				break;
			}
			const double dot = (cx * tr.nx + cy * tr.ny + cz * tr.nz) / len;
			if(dot < 0.25){
				validCollapse = false;
				break;
			}
		}
		if(!validCollapse)
			continue;

		// Commit collapse src -> dst
		remap[src] = dst;
		quadrics[dst].Add(quadrics[src]);
		++version[src];
		++version[dst];

		for(uint32_t tIdx : vertTris[src]){
			Tri &tr = tris[tIdx];
			if(!tr.alive) continue;
			for(int k = 0; k < 3; ++k)
				tr.v[k] = findRoot(tr.v[k]);
			if(tr.v[0] == tr.v[1] || tr.v[1] == tr.v[2] || tr.v[0] == tr.v[2]){
				tr.alive = 0;
				--liveTris;
			}else{
				const float *p0 = posAt(tr.v[0]), *p1 = posAt(tr.v[1]), *p2 = posAt(tr.v[2]);
				const double ex1 = double(p1[0]) - double(p0[0]);
				const double ey1 = double(p1[1]) - double(p0[1]);
				const double ez1 = double(p1[2]) - double(p0[2]);
				const double ex2 = double(p2[0]) - double(p0[0]);
				const double ey2 = double(p2[1]) - double(p0[1]);
				const double ez2 = double(p2[2]) - double(p0[2]);
				const double cx = ey1 * ez2 - ez1 * ey2;
				const double cy = ez1 * ex2 - ex1 * ez2;
				const double cz = ex1 * ey2 - ey1 * ex2;
				const double len = std::sqrt(cx * cx + cy * cy + cz * cz);
				if(len > 1e-10){
					tr.nx = float(cx / len);
					tr.ny = float(cy / len);
					tr.nz = float(cz / len);
				}
				vertTris[dst].push_back(tIdx);
			}
		}
		vertTris[src].clear();

		// Re-evaluate edges around dst
		for(uint32_t tIdx : vertTris[dst]){
			const Tri &tr = tris[tIdx];
			if(!tr.alive) continue;
			for(int k = 0; k < 3; ++k){
				const uint32_t nb = findRoot(tr.v[k]);
				if(nb != dst)
					pushEdge(dst, nb);
			}
		}
	}

	outIndices.reserve(size_t(liveTris) * 3);
	for(uint32_t t = 0; t < T; ++t){
		if(!tris[t].alive) continue;
		const uint32_t a = findRoot(tris[t].v[0]);
		const uint32_t b = findRoot(tris[t].v[1]);
		const uint32_t c = findRoot(tris[t].v[2]);
		if(a == b || b == c || a == c) continue;
		outIndices.push_back(uint16_t(a));
		outIndices.push_back(uint16_t(b));
		outIndices.push_back(uint16_t(c));
	}

	if(outIndices.size() < 3 || outIndices.size() >= indexCount){
		outIndices.clear();
		return false;
	}
	OptimizeVertexCacheForsyth(outIndices.data(), uint32_t(outIndices.size()), V);
	return true;
}

// ---------------------------------------------------------------------------
// Auto-LOD distance selection policy (VR-conservative surface distance)
// ---------------------------------------------------------------------------

constexpr uint32_t kAutoLodMinGeometryIndices = 576; // >= 192 triangles
constexpr uint32_t kAutoLodMinMeshIndices = 384;     // >= 128 triangles

inline uint32_t SelectAutoLodLevel(float distanceSq, float boundRadius, bool aggressive)
{
	if(!std::isfinite(distanceSq) || distanceSq <= 0.0f)
		return 0;
	const float radius = (std::isfinite(boundRadius) && boundRadius > 0.0f) ? boundRadius : 0.0f;
	const float surfaceDist = std::sqrt(distanceSq) - radius;
	const float lod2Dist = aggressive ? 100.0f : 135.0f;
	const float lod1Dist = aggressive ? 55.0f : 75.0f;
	if(surfaceDist >= lod2Dist)
		return 2;
	if(surfaceDist >= lod1Dist)
		return 1;
	return 0;
}

} // namespace MeshOptimize
