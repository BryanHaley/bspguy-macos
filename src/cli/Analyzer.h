#pragma once
#include <string>

class Bsp;

// Which sections to include. Everything off by default except the cheap ones, so
// scanning a whole game stays affordable.
struct AnalyzeOptions {
	bool summary = true;
	bool entities = true;
	bool textures = false;
	bool lighting = false;
	bool entgraph = false;
	bool floorplan = false;
	bool probes = false;

	int gridSpacing = 64;   // horizontal spacing of probe points
	int zStep = 8;          // vertical resolution when looking for floors
	int rayCount = 42;      // rays cast from each probe
	int maxRayProbes = 4000;// probes to raycast from, sampled evenly if there are more
	float entRadius = 256;  // "near this probe" distance for entities
	int floorplanCells = 48;// floorplan grid is at most this many cells wide

	bool full = false;      // include per-probe records, not just aggregates
};

std::string analyzeMap(Bsp* map, const AnalyzeOptions& opts);
