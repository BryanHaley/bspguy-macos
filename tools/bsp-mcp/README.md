# bspguy analyze MCP server

Exposes `bspguy analyze --json` over MCP so a corpus of BSPs can be studied
without pulling raw map data into a model's context.

## Setup

The server finds the bspguy binary automatically in `build/`. Override with
`BSPGUY_BIN`. Point it at a maps directory with `BSPGUY_MAPS`:

```bash
export BSPGUY_MAPS="/path/to/Half-Life/valve/maps"
```

`.mcp.json` in the repo root registers it for Claude Code. Results are cached
under `~/.cache/bspguy-analyze` keyed by map size, mtime and options, so
re-running a query is free. Override with `BSPGUY_CACHE`.

## Tools

| Tool | Cost | Purpose |
|---|---|---|
| `list_maps` | free | Enumerate BSPs |
| `analyze_map` | ~300 tok default, ~2.3k with `sections:["all"]` | Profile one map |
| `corpus_index` | ~1s per map, once | Build the cache |
| `corpus_stats` | free after indexing | Distribution of one metric across the corpus |
| `outliers` | free after indexing | Maps furthest from the median |
| `compare_maps` | free after indexing | Side by side metrics |

## CLI

The server is a thin wrapper; the command works standalone:

```bash
bspguy analyze c1a0.bsp -all > c1a0.json
bspguy analyze c1a0.bsp -probes -grid 32 -rays 66
```

Summary and entity counts are always included. `-textures`, `-lighting`,
`-entgraph`, `-floorplan` and `-probes` are opt in; `-all` enables everything.
See `bspguy analyze --help`.

## What the probe pass does

`-probes` is the expensive one. It samples a grid over the map, finds every
height where the player hull stops being solid (feet on floor), classifies each
spot as standing or crouch-only, then joins them into regions. Points sharing a
BSP leaf are connected for free; leaf-to-leaf steps are confirmed with a hull
trace that steps up first, the way the engine moves.

From a sample of the reachable points it casts a sphere of rays to measure
openness, ceiling height, sightlines and sky exposure, and collects the entity
classes within an interaction radius. Only aggregates and histograms are
returned unless `-full` is passed.

Tuning: `-grid` (default 64), `-rays` (42), `-radius` (256), `-maxprobes` (4000).
