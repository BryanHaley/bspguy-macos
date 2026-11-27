#include "Analyzer.h"
#include "Bsp.h"
#include "Entity.h"
#include "util.h"
#include "rad.h"
#include <algorithm>
#include <map>
#include <set>
#include <sstream>
#include <cmath>

// ---------------------------------------------------------------- json output

static string jesc(const string& s) {
	string out = "\"";
	for (size_t i = 0; i < s.size(); i++) {
		char c = s[i];
		switch (c) {
		case '"':  out += "\\\""; break;
		case '\\': out += "\\\\"; break;
		case '\n': out += "\\n"; break;
		case '\r': out += "\\r"; break;
		case '\t': out += "\\t"; break;
		default:
			if ((unsigned char)c < 0x20)
				out += ' ';
			else
				out += c;
		}
	}
	return out + "\"";
}

static string jnum(double v, int decimals = 2) {
	if (v != v || v > 1e30 || v < -1e30)
		return "0";

	char buf[64];
	snprintf(buf, sizeof(buf), "%.*f", decimals, v);

	string s = buf;
	if (s.find('.') != string::npos) {
		while (s.size() && s[s.size() - 1] == '0') s.erase(s.size() - 1);
		if (s.size() && s[s.size() - 1] == '.') s.erase(s.size() - 1);
	}
	return s.size() ? s : "0";
}

static string jint(long long v) {
	char buf[32];
	snprintf(buf, sizeof(buf), "%lld", v);
	return buf;
}

static string jvec(const vec3& v) {
	return "[" + jnum(v.x, 1) + "," + jnum(v.y, 1) + "," + jnum(v.z, 1) + "]";
}

// histogram as [count_in_bucket, ...] plus the range, which is far cheaper than
// shipping every sample
static string jhist(vector<float>& vals, int buckets, float lo, float hi) {
	vector<int> counts(buckets, 0);
	for (size_t i = 0; i < vals.size(); i++) {
		float t = (vals[i] - lo) / (hi - lo);
		int b = (int)(t * buckets);
		counts[clamp(b, 0, buckets - 1)]++;
	}

	string out = "{\"lo\":" + jnum(lo) + ",\"hi\":" + jnum(hi) + ",\"bins\":[";
	for (int i = 0; i < buckets; i++)
		out += (i ? "," : "") + jint(counts[i]);
	return out + "]}";
}

static float median(vector<float> v) {
	if (v.empty())
		return 0;
	sort(v.begin(), v.end());
	return v[v.size() / 2];
}

static float meanOf(const vector<float>& v) {
	if (v.empty())
		return 0;
	double sum = 0;
	for (size_t i = 0; i < v.size(); i++) sum += v[i];
	return (float)(sum / v.size());
}

// ---------------------------------------------------------------- geometry

// traceHull only walks clipnodes, so hull 0 point traces need their own descent
// through the visible bsp tree.
struct RayHit {
	float dist;
	bool hitSky;
};

static const float RAY_EPSILON = 0.03125f;

static bool traceNode(Bsp* map, int num, float p1f, float p2f, vec3 p1, vec3 p2,
		float& outFrac, int& outContents) {
	if (num < 0) {
		int contents = map->leaves[~num].nContents;
		if (contents == CONTENTS_SOLID || contents == CONTENTS_SKY) {
			outContents = contents;
			return false; // blocked
		}
		return true;
	}

	if (num >= map->nodeCount)
		return false;

	BSPNODE& node = map->nodes[num];
	BSPPLANE& plane = map->planes[node.iPlane];

	float t1 = dotProduct(plane.vNormal, p1) - plane.fDist;
	float t2 = dotProduct(plane.vNormal, p2) - plane.fDist;

	if (t1 >= 0 && t2 >= 0)
		return traceNode(map, node.iChildren[0], p1f, p2f, p1, p2, outFrac, outContents);
	if (t1 < 0 && t2 < 0)
		return traceNode(map, node.iChildren[1], p1f, p2f, p1, p2, outFrac, outContents);

	int side = t1 < 0 ? 1 : 0;
	float frac = side ? (t1 + RAY_EPSILON) / (t1 - t2) : (t1 - RAY_EPSILON) / (t1 - t2);
	if (frac != frac)
		return false;
	frac = clamp(frac, 0.0f, 1.0f);

	float midf = p1f + (p2f - p1f) * frac;
	vec3 mid = p1 + (p2 - p1) * frac;

	if (!traceNode(map, node.iChildren[side], p1f, midf, p1, mid, outFrac, outContents)) {
		if (outFrac > midf)
			outFrac = midf;
		return false;
	}

	if (!traceNode(map, node.iChildren[side ^ 1], midf, p2f, mid, p2, outFrac, outContents)) {
		if (outFrac > midf)
			outFrac = midf;
		return false;
	}

	return true;
}

static RayHit castRay(Bsp* map, const vec3& start, const vec3& dir, float maxDist) {
	RayHit hit;
	hit.dist = maxDist;
	hit.hitSky = false;

	vec3 end = start + dir * maxDist;
	float frac = 1.0f;
	int contents = CONTENTS_EMPTY;

	if (!traceNode(map, map->models[0].iHeadnodes[0], 0.0f, 1.0f, start, end, frac, contents)) {
		hit.dist = frac * maxDist;
		hit.hitSky = contents == CONTENTS_SKY;
	}

	return hit;
}

// evenly spread directions over a sphere
static vector<vec3> sphereDirections(int count) {
	vector<vec3> dirs;
	float golden = PI * (3.0f - sqrtf(5.0f));

	for (int i = 0; i < count; i++) {
		float y = 1.0f - (i / (float)(count - 1)) * 2.0f;
		float radius = sqrtf(max(0.0f, 1.0f - y * y));
		float theta = golden * i;
		dirs.push_back(vec3(cosf(theta) * radius, y, sinf(theta) * radius));
	}

	return dirs;
}

static float faceArea(Bsp* map, int faceIdx) {
	BSPFACE& face = map->faces[faceIdx];
	if (face.nEdges < 3)
		return 0;

	vector<vec3> verts;
	for (int e = 0; e < face.nEdges; e++) {
		int32_t edgeIdx = map->surfedges[face.iFirstEdge + e];
		BSPEDGE& edge = map->edges[abs(edgeIdx)];
		verts.push_back(map->verts[edgeIdx < 0 ? edge.iVertex[1] : edge.iVertex[0]]);
	}

	float area = 0;
	for (size_t i = 1; i + 1 < verts.size(); i++)
		area += crossProduct(verts[i] - verts[0], verts[i + 1] - verts[0]).length() * 0.5f;

	return area;
}

// ---------------------------------------------------------------- sections

static string sectionSummary(Bsp* map) {
	vec3 mins, maxs;
	map->get_bounding_box(mins, maxs);
	vec3 size = maxs - mins;

	string out = "\"summary\":{";
	out += "\"name\":" + jesc(map->name);
	out += ",\"mins\":" + jvec(mins) + ",\"maxs\":" + jvec(maxs);
	out += ",\"size\":" + jvec(size);
	out += ",\"volume_mu3\":" + jnum((double)size.x * size.y * size.z, 0);
	out += ",\"faces\":" + jint(map->faceCount);
	out += ",\"planes\":" + jint(map->planeCount);
	out += ",\"verts\":" + jint(map->vertCount);
	out += ",\"leaves\":" + jint(map->leafCount);
	out += ",\"nodes\":" + jint(map->nodeCount);
	out += ",\"models\":" + jint(map->modelCount);
	out += ",\"textures\":" + jint(map->textureCount);
	out += ",\"entities\":" + jint((long long)map->ents.size());
	out += ",\"lightdata_kb\":" + jnum(map->header.lump[LUMP_LIGHTING].nLength / 1024.0, 1);
	out += ",\"visdata_kb\":" + jnum(map->header.lump[LUMP_VISIBILITY].nLength / 1024.0, 1);
	out += ",\"lightstyles\":" + jint(map->lightstyle_count());

	vector<string> wads = map->get_wad_names();
	out += ",\"wads\":[";
	for (size_t i = 0; i < wads.size(); i++)
		out += (i ? "," : "") + jesc(wads[i]);
	out += "]}";

	return out;
}

static string sectionEntities(Bsp* map) {
	std::map<string, int> classCounts;
	int monsters = 0, weapons = 0, ammo = 0, items = 0, lights = 0, triggers = 0, doors = 0;
	string nextMap;

	for (size_t i = 0; i < map->ents.size(); i++) {
		string cname = map->ents[i]->getClassname();
		classCounts[cname]++;

		if (cname.find("monster_") == 0) monsters++;
		else if (cname.find("weapon_") == 0) weapons++;
		else if (cname.find("ammo_") == 0) ammo++;
		else if (cname.find("item_") == 0) items++;
		else if (cname.find("light") == 0) lights++;
		else if (cname.find("trigger_") == 0) triggers++;
		else if (cname.find("func_door") == 0) doors++;

		if (cname == "trigger_changelevel")
			nextMap = map->ents[i]->getKeyvalue("map");
	}

	string out = "\"entities\":{";
	out += "\"total\":" + jint((long long)map->ents.size());
	out += ",\"monsters\":" + jint(monsters);
	out += ",\"weapons\":" + jint(weapons);
	out += ",\"ammo\":" + jint(ammo);
	out += ",\"items\":" + jint(items);
	out += ",\"lights\":" + jint(lights);
	out += ",\"triggers\":" + jint(triggers);
	out += ",\"doors\":" + jint(doors);
	if (nextMap.size())
		out += ",\"next_map\":" + jesc(nextMap);

	out += ",\"by_class\":{";
	bool first = true;
	for (std::map<string, int>::iterator it = classCounts.begin(); it != classCounts.end(); it++) {
		out += (first ? "" : ",") + jesc(it->first) + ":" + jint(it->second);
		first = false;
	}
	out += "}}";

	return out;
}

static string sectionTextures(Bsp* map) {
	// weight by surface area, since a texture on one huge floor matters more than
	// one on twenty tiny trim faces
	std::map<int, double> areaByMip;
	std::map<int, int> facesByMip;
	double totalArea = 0;

	for (int i = 0; i < map->faceCount; i++) {
		BSPTEXTUREINFO& info = map->texinfos[map->faces[i].iTextureInfo];
		float area = faceArea(map, i);
		areaByMip[info.iMiptex] += area;
		facesByMip[info.iMiptex]++;
		totalArea += area;
	}

	vector<pair<double, int> > sorted;
	for (std::map<int, double>::iterator it = areaByMip.begin(); it != areaByMip.end(); it++)
		sorted.push_back(make_pair(it->second, it->first));
	sort(sorted.rbegin(), sorted.rend());

	string out = "\"textures\":{\"total_area_mu2\":" + jnum(totalArea, 0);
	out += ",\"distinct_used\":" + jint((long long)sorted.size());
	out += ",\"top\":[";

	int shown = (int)min((size_t)25, sorted.size());
	for (int i = 0; i < shown; i++) {
		BSPMIPTEX* tex = map->get_texture(sorted[i].second);
		string name = tex ? tex->szName : "?";
		out += (i ? "," : "");
		out += "{\"name\":" + jesc(name);
		out += ",\"pct\":" + jnum(totalArea > 0 ? 100.0 * sorted[i].first / totalArea : 0, 1);
		out += ",\"faces\":" + jint(facesByMip[sorted[i].second]);
		if (tex)
			out += ",\"size\":[" + jint(tex->nWidth) + "," + jint(tex->nHeight) + "]";
		out += "}";
	}
	out += "]}";

	return out;
}

static string sectionLighting(Bsp* map) {
	// average the lightmap lump directly. It is already rgb bytes, so this gives
	// the map's overall brightness and colour cast for almost no work.
	byte* light = (byte*)map->lumps[LUMP_LIGHTING];
	int len = map->header.lump[LUMP_LIGHTING].nLength;

	double r = 0, g = 0, b = 0;
	int samples = len / 3;
	int stride = max(1, samples / 200000); // cap the work on huge maps
	int counted = 0;

	for (int i = 0; i < samples; i += stride) {
		r += light[i * 3 + 0];
		g += light[i * 3 + 1];
		b += light[i * 3 + 2];
		counted++;
	}

	if (counted) { r /= counted; g /= counted; b /= counted; }

	std::map<string, int> lightClasses;
	vector<float> brightness;
	std::map<string, int> colorCounts;

	for (size_t i = 0; i < map->ents.size(); i++) {
		Entity* ent = map->ents[i];
		string cname = ent->getClassname();
		if (cname.find("light") != 0)
			continue;

		lightClasses[cname]++;

		string val = ent->getKeyvalue("_light");
		if (val.empty())
			continue;

		vector<string> parts = splitString(val, " ");
		if (parts.size() >= 3) {
			char buf[32];
			snprintf(buf, sizeof(buf), "%d %d %d", atoi(parts[0].c_str()), atoi(parts[1].c_str()),
				atoi(parts[2].c_str()));
			colorCounts[buf]++;
		}
		if (parts.size() >= 4)
			brightness.push_back((float)atof(parts[3].c_str()));
	}

	string out = "\"lighting\":{";
	out += "\"lightmap_mean_rgb\":[" + jnum(r, 1) + "," + jnum(g, 1) + "," + jnum(b, 1) + "]";
	out += ",\"lightmap_mean_luma\":" + jnum(0.2126 * r + 0.7152 * g + 0.0722 * b, 1);
	out += ",\"lightstyles\":" + jint(map->lightstyle_count());

	out += ",\"light_classes\":{";
	bool first = true;
	for (std::map<string, int>::iterator it = lightClasses.begin(); it != lightClasses.end(); it++) {
		out += (first ? "" : ",") + jesc(it->first) + ":" + jint(it->second);
		first = false;
	}
	out += "}";

	vector<pair<int, string> > colors;
	for (std::map<string, int>::iterator it = colorCounts.begin(); it != colorCounts.end(); it++)
		colors.push_back(make_pair(it->second, it->first));
	sort(colors.rbegin(), colors.rend());

	out += ",\"top_light_colors\":[";
	for (size_t i = 0; i < colors.size() && i < 8; i++) {
		out += (i ? "," : "");
		out += "{\"rgb\":" + jesc(colors[i].second) + ",\"count\":" + jint(colors[i].first) + "}";
	}
	out += "]";

	if (brightness.size()) {
		out += ",\"brightness_median\":" + jnum(median(brightness), 0);
		out += ",\"brightness_mean\":" + jnum(meanOf(brightness), 0);
	}

	return out + "}";
}

static string sectionEntGraph(Bsp* map) {
	// targetname -> target edges, which is the map's scripting skeleton
	std::map<string, int> nameToIdx;
	for (size_t i = 0; i < map->ents.size(); i++) {
		string tname = map->ents[i]->getTargetname();
		if (tname.size())
			nameToIdx[tname] = (int)i;
	}

	const char* targetKeys[] = { "target", "killtarget", "netname", "message" };
	vector<string> edges;
	int dangling = 0;

	for (size_t i = 0; i < map->ents.size(); i++) {
		Entity* ent = map->ents[i];
		for (int k = 0; k < 4; k++) {
			string t = ent->getKeyvalue(targetKeys[k]);
			if (t.empty())
				continue;
			if (!nameToIdx.count(t)) {
				if (k < 2) dangling++;
				continue;
			}
			Entity* dst = map->ents[nameToIdx[t]];
			edges.push_back("[" + jesc(ent->getClassname()) + "," + jesc(dst->getClassname())
				+ "," + jesc(t) + "]");
		}
	}

	string out = "\"entgraph\":{\"named\":" + jint((long long)nameToIdx.size());
	out += ",\"edges\":" + jint((long long)edges.size());
	out += ",\"dangling_targets\":" + jint(dangling);
	out += ",\"edge_list\":[";
	for (size_t i = 0; i < edges.size(); i++)
		out += (i ? "," : "") + edges[i];
	out += "]}";

	return out;
}

// ---------------------------------------------------------------- probe grid

struct Probe {
	vec3 pos;
	int leaf;        // hull 0 leaf this point sits in
	int mode;        // 0 = stand, 1 = crouch only
	bool reachable;  // flood fill from the player start reached it
	bool playable;   // sits in a region large enough to be real space
	bool viaJump;
	float openness;
	float maxSight;
	float ceiling;
	float floorGap;
	float skyFrac;
};

static const int MODE_STAND = 0;
static const int MODE_CROUCH = 1;

static int contentsAt(Bsp* map, const vec3& p, int hull) {
	return map->pointContents(map->models[0].iHeadnodes[hull], p, hull);
}

static int ufFind(vector<int>& parent, int i) {
	while (parent[i] != i) {
		parent[i] = parent[parent[i]];
		i = parent[i];
	}
	return i;
}

static void ufUnion(vector<int>& parent, int a, int b) {
	a = ufFind(parent, a);
	b = ufFind(parent, b);
	if (a != b)
		parent[b] = a;
}

static string sectionProbes(Bsp* map, const AnalyzeOptions& opts) {
	vec3 mins, maxs;
	map->get_bounding_box(mins, maxs);

	int emptyLeaves = 0;
	for (int i = 0; i < map->leafCount; i++)
		if (map->leaves[i].nContents == CONTENTS_EMPTY)
			emptyLeaves++;

	vector<Probe> probes;
	float spacing = (float)opts.gridSpacing;
	float zStep = (float)opts.zStep;

	// Walk each column bottom to top. A standable spot is where the player hull
	// stops being solid, which is the hull-expanded way of saying "feet on floor".
	for (float x = mins.x + spacing * 0.5f; x < maxs.x; x += spacing) {
		for (float y = mins.y + spacing * 0.5f; y < maxs.y; y += spacing) {
			// A hull always clears the floor at its own half height, so the crouch hull
			// goes empty below the standing one on the same floor. Collect the standing
			// floors first, then only keep crouch spots that have no standing spot above.
			vector<float> standZ, crouchZ;
			bool prevStandSolid = true;
			bool prevCrouchSolid = true;

			for (float z = mins.z; z < maxs.z; z += zStep) {
				vec3 p(x, y, z);
				bool standSolid = contentsAt(map, p, 1) == CONTENTS_SOLID;
				bool crouchSolid = contentsAt(map, p, 3) == CONTENTS_SOLID;

				if (!standSolid && prevStandSolid)
					standZ.push_back(z);
				if (!crouchSolid && prevCrouchSolid && standSolid
						&& contentsAt(map, vec3(x, y, z + 16), 1) == CONTENTS_SOLID
						&& contentsAt(map, vec3(x, y, z + 32), 1) == CONTENTS_SOLID)
					crouchZ.push_back(z);

				prevStandSolid = standSolid;
				prevCrouchSolid = crouchSolid;
			}

			const float SAME_FLOOR = 40.0f; // stand origin sits about 18 above the crouch one

			for (size_t i = 0; i < standZ.size(); i++) {
				Probe probe;
				probe.pos = vec3(x, y, standZ[i]);
				probe.leaf = map->get_leaf(probe.pos, 0);
				probe.mode = MODE_STAND;
				probe.reachable = false;
				probe.playable = false;
				probe.viaJump = false;
				probe.openness = probe.maxSight = probe.ceiling = probe.floorGap = probe.skyFrac = 0;
				probes.push_back(probe);
			}

			for (size_t i = 0; i < crouchZ.size(); i++) {
				bool standsHere = false;
				for (size_t k = 0; k < standZ.size(); k++) {
					if (standZ[k] >= crouchZ[i] && standZ[k] - crouchZ[i] <= SAME_FLOOR) {
						standsHere = true;
						break;
					}
				}
				if (standsHere)
					continue;

				Probe probe;
				probe.pos = vec3(x, y, crouchZ[i]);
				probe.leaf = map->get_leaf(probe.pos, 0);
				probe.mode = MODE_CROUCH;
				probe.reachable = false;
				probe.playable = false;
				probe.viaJump = false;
				probe.openness = probe.maxSight = probe.ceiling = probe.floorGap = probe.skyFrac = 0;
				probes.push_back(probe);
			}
		}
	}

	// index probes by column so neighbour lookups stay cheap
	std::map<long long, vector<int> > byColumn;
	for (size_t i = 0; i < probes.size(); i++) {
		long long cx = (long long)floorf((probes[i].pos.x - mins.x) / spacing);
		long long cy = (long long)floorf((probes[i].pos.y - mins.y) / spacing);
		byColumn[cx * 100000 + cy].push_back((int)i);
	}

	// flood fill from the player start to find what is actually reachable
	const float STEP_HEIGHT = 18.0f;
	const float JUMP_HEIGHT = 45.0f;

	vec3 startPos;
	bool haveStart = false;
	for (size_t i = 0; i < map->ents.size(); i++) {
		string cname = map->ents[i]->getClassname();
		if (cname == "info_player_start" || cname == "info_player_deathmatch") {
			startPos = map->ents[i]->getOrigin();
			haveStart = true;
			break;
		}
	}

	int startIdx = -1;
	if (haveStart) {
		int startLeaf = map->get_leaf(startPos, 0);
		float bestInLeaf = 1e30f, bestAny = 1e30f;
		int anyIdx = -1;

		for (size_t i = 0; i < probes.size(); i++) {
			float d = (probes[i].pos - startPos).length();
			if (probes[i].leaf == startLeaf && d < bestInLeaf) {
				bestInLeaf = d;
				startIdx = (int)i;
			}
			if (d < bestAny) { bestAny = d; anyIdx = (int)i; }
		}

		if (startIdx < 0)
			startIdx = anyIdx;
	}

	// The bsp tree already carved the open space into leaves, so anything sharing a
	// leaf is trivially connected. That does the heavy lifting and leaves only the
	// leaf-to-leaf steps to test geometrically.
	vector<int> parent(probes.size());
	for (size_t i = 0; i < probes.size(); i++)
		parent[i] = (int)i;

	std::map<int, int> firstInLeaf;
	for (size_t i = 0; i < probes.size(); i++) {
		std::map<int, int>::iterator it = firstInLeaf.find(probes[i].leaf);
		if (it == firstInLeaf.end())
			firstInLeaf[probes[i].leaf] = (int)i;
		else
			ufUnion(parent, it->second, (int)i);
	}

	int jumpCount = 0;
	for (size_t i = 0; i < probes.size(); i++) {
		long long cx = (long long)floorf((probes[i].pos.x - mins.x) / spacing);
		long long cy = (long long)floorf((probes[i].pos.y - mins.y) / spacing);

		for (int dx = -1; dx <= 1; dx++) {
			for (int dy = -1; dy <= 1; dy++) {
				if (!dx && !dy)
					continue;

				std::map<long long, vector<int> >::iterator it =
					byColumn.find((cx + dx) * 100000 + (cy + dy));
				if (it == byColumn.end())
					continue;

				for (size_t k = 0; k < it->second.size(); k++) {
					int n = it->second[k];
					if (probes[n].leaf == probes[i].leaf)
						continue; // already joined above
					if (ufFind(parent, n) == ufFind(parent, (int)i))
						continue;

					float dz = probes[n].pos.z - probes[i].pos.z;
					if (dz > JUMP_HEIGHT)
						continue; // too high to climb even with a jump

					// step up first, like the engine does, then see if the move is clear
					vec3 from = probes[i].pos + vec3(0, 0, STEP_HEIGHT);
					vec3 to = probes[n].pos + vec3(0, 0, STEP_HEIGHT);

					TraceResult tr;
					map->traceHull(from, to, 1, &tr);
					if (tr.flFraction < 0.99f)
						continue; // something solid in the way

					if (dz > STEP_HEIGHT) {
						probes[n].viaJump = true;
						jumpCount++;
					}
					ufUnion(parent, (int)i, n);
				}
			}
		}
	}

	// Ladders, lifts and teleports move the player between regions the geometry
	// alone keeps apart. Join anything sharing one of those brushes.
	int bridged = 0;
	std::map<string, vec3> destByName;
	for (size_t i = 0; i < map->ents.size(); i++) {
		string tname = map->ents[i]->getTargetname();
		if (tname.size())
			destByName[tname] = map->ents[i]->getOrigin();
	}

	for (size_t e = 0; e < map->ents.size(); e++) {
		Entity* ent = map->ents[e];
		string cname = ent->getClassname();

		bool traversal = cname == "func_ladder" || cname == "func_train"
			|| cname == "func_tracktrain" || cname == "func_plat"
			|| cname == "func_trackchange" || cname == "func_door"
			|| cname == "func_door_rotating" || cname == "trigger_teleport";
		if (!traversal || !ent->isBspModel())
			continue;

		vec3 bmins, bmaxs;
		map->get_model_vertex_bounds(ent->getBspModelIdx(), bmins, bmaxs);
		vec3 origin = ent->getOrigin();
		// ladders are thin and sit flush against a wall, so the floor probes at each
		// end land outside the brush itself
		bmins = bmins + origin - vec3(64, 64, 48);
		bmaxs = bmaxs + origin + vec3(64, 64, 48);

		// only look at the columns the brush actually covers
		long long cx0 = (long long)floorf((bmins.x - mins.x) / spacing);
		long long cx1 = (long long)floorf((bmaxs.x - mins.x) / spacing);
		long long cy0 = (long long)floorf((bmins.y - mins.y) / spacing);
		long long cy1 = (long long)floorf((bmaxs.y - mins.y) / spacing);

		int anchor = -1;
		for (long long cx = cx0; cx <= cx1; cx++) {
			for (long long cy = cy0; cy <= cy1; cy++) {
				std::map<long long, vector<int> >::iterator col =
					byColumn.find(cx * 100000 + cy);
				if (col == byColumn.end())
					continue;

				for (size_t k = 0; k < col->second.size(); k++) {
					int i = col->second[k];
					vec3& p = probes[i].pos;
					if (p.z < bmins.z || p.z > bmaxs.z)
						continue;

					if (anchor < 0) {
						anchor = i;
					}
					else if (ufFind(parent, anchor) != ufFind(parent, i)) {
						ufUnion(parent, anchor, i);
						bridged++;
					}
				}
			}
		}

		// a teleport also joins its destination, wherever that is
		if (cname == "trigger_teleport" && anchor >= 0) {
			std::map<string, vec3>::iterator it = destByName.find(ent->getKeyvalue("target"));
			if (it != destByName.end()) {
				int best = -1;
				float bestDist = 1e30f;
				for (size_t i = 0; i < probes.size(); i++) {
					float d = (probes[i].pos - it->second).length();
					if (d < bestDist) { bestDist = d; best = (int)i; }
				}
				if (best >= 0 && bestDist < 256 && ufFind(parent, best) != ufFind(parent, anchor)) {
					ufUnion(parent, anchor, best);
					bridged++;
				}
			}
		}
	}

	std::map<int, int> componentSize;
	for (size_t i = 0; i < probes.size(); i++)
		componentSize[ufFind(parent, (int)i)]++;

	// Mid chapter maps have no player start, they are entered through a landmark.
	// Fall back to the biggest connected region so those maps still report something.
	int rootOfInterest = -1;
	bool usedStart = false;
	if (startIdx >= 0) {
		int root = ufFind(parent, startIdx);
		if (componentSize[root] * 20 >= (int)probes.size()) {
			rootOfInterest = root;
			usedStart = true;
		}
	}

	if (!usedStart) {
		int best = 0;
		for (std::map<int, int>::iterator it = componentSize.begin(); it != componentSize.end(); it++) {
			if (it->second > best) {
				best = it->second;
				rootOfInterest = it->first;
			}
		}
	}

	if (rootOfInterest >= 0) {
		for (size_t i = 0; i < probes.size(); i++)
			probes[i].reachable = ufFind(parent, (int)i) == rootOfInterest;
	}

	// Traversal we cannot simulate (drops, trains mid-route, scripted moves) still
	// splits regions apart, so measuring only what the flood fill reached would bias
	// every statistic below. Sample from all regions of real size instead, and keep
	// the strict number alongside as a connectivity diagnostic.
	int playableMin = max(3, (int)probes.size() / 100);
	int playableCount = 0;
	vector<int> rayTargets;

	for (size_t i = 0; i < probes.size(); i++) {
		probes[i].playable = componentSize[ufFind(parent, (int)i)] >= playableMin;
		if (probes[i].playable) {
			playableCount++;
			rayTargets.push_back((int)i);
		}
	}

	int rayStride = 1;
	if ((int)rayTargets.size() > opts.maxRayProbes)
		rayStride = (int)rayTargets.size() / opts.maxRayProbes + 1;

	vector<vec3> dirs = sphereDirections(opts.rayCount);
	float maxRay = (maxs - mins).length();

	vector<float> opennessVals, ceilingVals, sightVals, skyVals;
	vector<int> sampled;

	for (size_t t = 0; t < rayTargets.size(); t += rayStride) {
		int i = rayTargets[t];
		Probe& probe = probes[i];

		double sum = 0;
		float maxDist = 0;
		int skyHits = 0;

		for (size_t d = 0; d < dirs.size(); d++) {
			RayHit hit = castRay(map, probe.pos, dirs[d], maxRay);
			sum += hit.dist;
			maxDist = max(maxDist, hit.dist);
			if (hit.hitSky) skyHits++;
		}

		probe.openness = (float)(sum / dirs.size());
		probe.maxSight = maxDist;
		probe.skyFrac = skyHits / (float)dirs.size();
		probe.ceiling = castRay(map, probe.pos, vec3(0, 0, 1), maxRay).dist;
		probe.floorGap = castRay(map, probe.pos, vec3(0, 0, -1), maxRay).dist;

		opennessVals.push_back(probe.openness);
		ceilingVals.push_back(probe.ceiling);
		sightVals.push_back(probe.maxSight);
		skyVals.push_back(probe.skyFrac);
		sampled.push_back(i);
	}

	// what the player could interact with from each spot
	std::map<string, int> nearClassCounts;
	int probesNearAnything = 0;

	vector<pair<vec3, string> > entPoints;
	for (size_t i = 0; i < map->ents.size(); i++) {
		Entity* ent = map->ents[i];
		string cname = ent->getClassname();
		if (cname == "worldspawn" || cname.find("light") == 0 || cname.find("info_") == 0)
			continue;
		entPoints.push_back(make_pair(ent->getOrigin(), cname));
	}

	float radiusSq = opts.entRadius * opts.entRadius;
	for (size_t s = 0; s < sampled.size(); s++) {
		vec3& p = probes[sampled[s]].pos;
		set<string> near;

		for (size_t e = 0; e < entPoints.size(); e++) {
			vec3 d = entPoints[e].first - p;
			if (d.x * d.x + d.y * d.y + d.z * d.z <= radiusSq)
				near.insert(entPoints[e].second);
		}

		if (near.size())
			probesNearAnything++;
		for (set<string>::iterator it = near.begin(); it != near.end(); it++)
			nearClassCounts[*it]++;
	}

	int standCount = 0, crouchCount = 0, reachableCount = 0;
	for (size_t i = 0; i < probes.size(); i++) {
		if (probes[i].mode == MODE_STAND) standCount++; else crouchCount++;
		if (probes[i].reachable) reachableCount++;
	}

	string out = "\"probes\":{";
	out += "\"grid_spacing\":" + jint(opts.gridSpacing);
	out += ",\"z_step\":" + jint(opts.zStep);
	out += ",\"rays_per_probe\":" + jint(opts.rayCount);
	out += ",\"points\":" + jint((long long)probes.size());
	out += ",\"stand\":" + jint(standCount);
	out += ",\"crouch_only\":" + jint(crouchCount);
	out += ",\"reachable\":" + jint(reachableCount);
	out += ",\"reachable_pct\":" + jnum(probes.size() ? 100.0 * reachableCount / probes.size() : 0, 1);
	out += ",\"playable\":" + jint(playableCount);
	out += ",\"playable_pct\":" + jnum(probes.size() ? 100.0 * playableCount / probes.size() : 0, 1);
	out += ",\"entity_bridges\":" + jint(bridged);
	out += ",\"stats_measured_over\":\"playable\"";
	out += ",\"jump_links\":" + jint(jumpCount);
	out += ",\"components\":" + jint((long long)componentSize.size());
	out += ",\"leaves_occupied\":" + jint((long long)firstInLeaf.size());
	out += ",\"empty_leaves_in_tree\":" + jint(emptyLeaves);
	out += ",\"raycast_sample\":" + jint((long long)sampled.size());
	out += ",\"reach_origin\":" + jesc(usedStart ? "player_start" : "largest_region");
	out += ",\"playable_area_mu2\":" + jnum((double)playableCount * spacing * spacing, 0);

	if (sampled.size()) {
		out += ",\"openness_mean\":" + jnum(meanOf(opennessVals), 1);
		out += ",\"openness_median\":" + jnum(median(opennessVals), 1);
		out += ",\"ceiling_median\":" + jnum(median(ceilingVals), 1);
		out += ",\"sightline_median\":" + jnum(median(sightVals), 1);
		out += ",\"sightline_max\":" + jnum(*max_element(sightVals.begin(), sightVals.end()), 1);
		out += ",\"sky_exposed_pct\":" + jnum(100.0 * meanOf(skyVals), 1);
		out += ",\"openness_hist\":" + jhist(opennessVals, 12, 0, 1024);
		out += ",\"ceiling_hist\":" + jhist(ceilingVals, 12, 0, 512);
		out += ",\"sightline_hist\":" + jhist(sightVals, 12, 0, 4096);
	}

	out += ",\"near_entity_pct\":" + jnum(sampled.size() ? 100.0 * probesNearAnything / sampled.size() : 0, 1);
	out += ",\"interaction_radius\":" + jnum(opts.entRadius, 0);
	out += ",\"near_classes\":{";
	vector<pair<int, string> > nearSorted;
	for (std::map<string, int>::iterator it = nearClassCounts.begin(); it != nearClassCounts.end(); it++)
		nearSorted.push_back(make_pair(it->second, it->first));
	sort(nearSorted.rbegin(), nearSorted.rend());
	for (size_t i = 0; i < nearSorted.size() && i < 30; i++)
		out += (i ? "," : "") + jesc(nearSorted[i].second) + ":" + jint(nearSorted[i].first);
	out += "}";

	if (opts.full) {
		out += ",\"points_detail\":[";
		for (size_t s = 0; s < sampled.size(); s++) {
			Probe& probe = probes[sampled[s]];
			out += (s ? "," : "");
			out += "{\"p\":" + jvec(probe.pos);
			out += ",\"m\":" + jint(probe.mode);
			out += ",\"r\":" + jint(probe.reachable ? 1 : 0);
			out += ",\"open\":" + jnum(probe.openness, 0);
			out += ",\"ceil\":" + jnum(probe.ceiling, 0);
			out += ",\"sight\":" + jnum(probe.maxSight, 0);
			out += ",\"sky\":" + jnum(probe.skyFrac, 2);
			out += "}";
		}
		out += "]";
	}

	return out + "}";
}

static string sectionFloorplan(Bsp* map, const AnalyzeOptions& opts) {
	vec3 mins, maxs;
	map->get_bounding_box(mins, maxs);
	vec3 size = maxs - mins;

	float cell = max(size.x, size.y) / opts.floorplanCells;
	if (cell < 1)
		cell = 1;

	int w = (int)(size.x / cell) + 1;
	int h = (int)(size.y / cell) + 1;

	string out = "\"floorplan\":{\"cell_mu\":" + jnum(cell, 0);
	out += ",\"w\":" + jint(w) + ",\"h\":" + jint(h);
	out += ",\"origin\":" + jvec(mins);
	out += ",\"legend\":\"# open space somewhere in the column, . solid\"";
	out += ",\"rows\":[";

	for (int gy = 0; gy < h; gy++) {
		string row;
		for (int gx = 0; gx < w; gx++) {
			float x = mins.x + (gx + 0.5f) * cell;
			float y = mins.y + (gy + 0.5f) * cell;

			bool open = false;
			for (float z = mins.z; z < maxs.z && !open; z += 32.0f)
				open = contentsAt(map, vec3(x, y, z), 1) != CONTENTS_SOLID;

			row += open ? '#' : '.';
		}
		out += (gy ? "," : "") + jesc(row);
	}

	return out + "]}";
}

// ---------------------------------------------------------------- entry point

string analyzeMap(Bsp* map, const AnalyzeOptions& opts) {
	string out = "{\"map\":" + jesc(map->name) + ",\"path\":" + jesc(map->path);

	if (opts.summary)   out += "," + sectionSummary(map);
	if (opts.entities)  out += "," + sectionEntities(map);
	if (opts.textures)  out += "," + sectionTextures(map);
	if (opts.lighting)  out += "," + sectionLighting(map);
	if (opts.entgraph)  out += "," + sectionEntGraph(map);
	if (opts.floorplan) out += "," + sectionFloorplan(map, opts);
	if (opts.probes)    out += "," + sectionProbes(map, opts);

	return out + "}\n";
}
