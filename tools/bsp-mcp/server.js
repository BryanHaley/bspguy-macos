#!/usr/bin/env node
// MCP server over bspguy's analyze command. Every tool returns aggregates rather
// than raw lumps, so a whole game fits in one session.

const { execFile } = require("child_process");
const fs = require("fs");
const path = require("path");
const os = require("os");

const BIN = process.env.BSPGUY_BIN || findBinary();
const MAPS_DIR = process.env.BSPGUY_MAPS || "";
const CACHE_DIR = process.env.BSPGUY_CACHE
  || path.join(os.homedir(), ".cache", "bspguy-analyze");

function findBinary() {
  const root = path.resolve(__dirname, "..", "..");
  const candidates = [
    path.join(root, "build", "bspguy.app", "Contents", "MacOS", "bspguy"),
    path.join(root, "build", "bspguy"),
    path.join(root, "build", "Release", "bspguy.exe"),
  ];
  return candidates.find(fs.existsSync) || "bspguy";
}

// ---------------------------------------------------------------- analysis

const SECTIONS = ["textures", "lighting", "entgraph", "floorplan", "probes"];

function cacheKey(mapPath, args) {
  const stat = fs.statSync(mapPath);
  const tag = [path.basename(mapPath), stat.size, Math.floor(stat.mtimeMs), args.join(",")].join("_");
  return tag.replace(/[^A-Za-z0-9_.-]/g, "-") + ".json";
}

// Accept a full path, or a bare name like "c1a0" / "c1a0.bsp" from list_maps
function resolveMap(m) {
  if (fs.existsSync(m)) return m;
  if (MAPS_DIR) {
    const p = path.join(MAPS_DIR, m.toLowerCase().endsWith(".bsp") ? m : m + ".bsp");
    if (fs.existsSync(p)) return p;
  }
  return m;
}

function runAnalyze(mapPath, args) {
  mapPath = resolveMap(mapPath);
  return new Promise((resolve, reject) => {
    fs.mkdirSync(CACHE_DIR, { recursive: true });
    const cacheFile = path.join(CACHE_DIR, cacheKey(mapPath, args));

    if (fs.existsSync(cacheFile)) {
      try {
        return resolve(JSON.parse(fs.readFileSync(cacheFile, "utf8")));
      } catch (e) { /* fall through and recompute */ }
    }

    execFile(BIN, ["analyze", mapPath, ...args], { maxBuffer: 256 * 1024 * 1024 },
      (err, stdout) => {
        if (err && !stdout) return reject(new Error(`bspguy failed: ${err.message}`));
        const start = stdout.indexOf("{");
        if (start < 0) return reject(new Error("no json in bspguy output"));
        let parsed;
        try {
          parsed = JSON.parse(stdout.slice(start));
        } catch (e) {
          return reject(new Error("could not parse bspguy json: " + e.message));
        }
        fs.writeFileSync(cacheFile, JSON.stringify(parsed));
        resolve(parsed);
      });
  });
}

function sectionArgs(sections) {
  if (!sections || !sections.length) return [];
  if (sections.includes("all")) return ["-all"];
  return sections.filter(s => SECTIONS.includes(s)).map(s => "-" + s);
}

function listMaps(dir) {
  const d = dir || MAPS_DIR;
  if (!d) throw new Error("no maps directory; pass dir or set BSPGUY_MAPS");
  return fs.readdirSync(d)
    .filter(f => f.toLowerCase().endsWith(".bsp"))
    .sort()
    .map(f => path.join(d, f));
}

// dotted lookup so tools can address any metric uniformly
function pluck(obj, dotted) {
  return dotted.split(".").reduce((o, k) => (o == null ? undefined : o[k]), obj);
}

function describe(values) {
  const nums = values.filter(v => typeof v === "number" && isFinite(v)).sort((a, b) => a - b);
  if (!nums.length) return null;
  const sum = nums.reduce((a, b) => a + b, 0);
  const at = q => nums[Math.min(nums.length - 1, Math.floor(q * nums.length))];
  return {
    n: nums.length,
    min: nums[0],
    p25: at(0.25),
    median: at(0.5),
    p75: at(0.75),
    max: nums[nums.length - 1],
    mean: +(sum / nums.length).toFixed(2),
  };
}

// ---------------------------------------------------------------- tools

const TOOLS = [
  {
    name: "list_maps",
    description: "List BSP files in a directory. Cheap; call before anything else.",
    inputSchema: {
      type: "object",
      properties: { dir: { type: "string", description: "maps directory (defaults to BSPGUY_MAPS)" } },
    },
  },
  {
    name: "analyze_map",
    description:
      "Profile one map. Summary and entity counts always included (~300 tokens). "
      + "Add sections for more detail; 'probes' is the expensive reachability/raycast pass. "
      + "Results are cached per map+options.",
    inputSchema: {
      type: "object",
      properties: {
        map: { type: "string", description: "path to a .bsp" },
        sections: {
          type: "array",
          items: { type: "string", enum: [...SECTIONS, "all"] },
          description: "extra sections to include",
        },
        grid: { type: "number", description: "probe spacing in map units (default 64)" },
        rays: { type: "number", description: "rays per probe (default 42)" },
        radius: { type: "number", description: "interaction radius for nearby entities (default 256)" },
        full: { type: "boolean", description: "include per-probe records (large)" },
      },
      required: ["map"],
    },
  },
  {
    name: "corpus_index",
    description:
      "Analyze every map in a directory and cache the results. Returns only a count "
      + "and any failures, not the data. Run once, then use corpus_stats/outliers/compare_maps.",
    inputSchema: {
      type: "object",
      properties: {
        dir: { type: "string" },
        sections: { type: "array", items: { type: "string", enum: [...SECTIONS, "all"] } },
      },
    },
  },
  {
    name: "corpus_stats",
    description:
      "Distribution of one metric across all indexed maps. This is how you answer "
      + "'what is typical' without reading every map. Metric is a dotted path, "
      + "e.g. probes.ceiling_median or summary.faces.",
    inputSchema: {
      type: "object",
      properties: {
        metric: { type: "string" },
        dir: { type: "string" },
        sections: { type: "array", items: { type: "string", enum: [...SECTIONS, "all"] } },
      },
      required: ["metric"],
    },
  },
  {
    name: "outliers",
    description:
      "Maps furthest from the corpus median for a metric. Use it to pick the few "
      + "maps worth studying in depth.",
    inputSchema: {
      type: "object",
      properties: {
        metric: { type: "string" },
        count: { type: "number", description: "how many to return each side (default 5)" },
        dir: { type: "string" },
        sections: { type: "array", items: { type: "string", enum: [...SECTIONS, "all"] } },
      },
      required: ["metric"],
    },
  },
  {
    name: "compare_maps",
    description: "Side by side metric comparison for a few maps.",
    inputSchema: {
      type: "object",
      properties: {
        maps: { type: "array", items: { type: "string" } },
        metrics: { type: "array", items: { type: "string" } },
        sections: { type: "array", items: { type: "string", enum: [...SECTIONS, "all"] } },
      },
      required: ["maps", "metrics"],
    },
  },
];

async function callTool(name, args) {
  switch (name) {
    case "list_maps": {
      const maps = listMaps(args.dir);
      return { count: maps.length, maps: maps.map(m => path.basename(m)), dir: args.dir || MAPS_DIR };
    }

    case "analyze_map": {
      const extra = sectionArgs(args.sections);
      if (args.grid) extra.push("-grid", String(args.grid));
      if (args.rays) extra.push("-rays", String(args.rays));
      if (args.radius) extra.push("-radius", String(args.radius));
      if (args.full) extra.push("-full");
      return await runAnalyze(args.map, extra);
    }

    case "corpus_index": {
      const maps = listMaps(args.dir);
      const extra = sectionArgs(args.sections);
      const failed = [];
      for (const m of maps) {
        try { await runAnalyze(m, extra); } catch (e) { failed.push(path.basename(m) + ": " + e.message); }
      }
      return { indexed: maps.length - failed.length, failed };
    }

    case "corpus_stats": {
      const maps = listMaps(args.dir);
      const extra = sectionArgs(args.sections);
      const values = [];
      for (const m of maps) {
        try {
          const v = pluck(await runAnalyze(m, extra), args.metric);
          if (typeof v === "number") values.push(v);
        } catch (e) { /* skip unreadable maps */ }
      }
      const stats = describe(values);
      if (!stats) throw new Error(`no numeric values for '${args.metric}'. Did you request the right section?`);
      return { metric: args.metric, maps: maps.length, ...stats };
    }

    case "outliers": {
      const maps = listMaps(args.dir);
      const extra = sectionArgs(args.sections);
      const rows = [];
      for (const m of maps) {
        try {
          const v = pluck(await runAnalyze(m, extra), args.metric);
          if (typeof v === "number") rows.push({ map: path.basename(m, ".bsp"), value: v });
        } catch (e) { /* skip */ }
      }
      if (!rows.length) throw new Error(`no numeric values for '${args.metric}'`);
      rows.sort((a, b) => a.value - b.value);
      const n = args.count || 5;
      const stats = describe(rows.map(r => r.value));
      return { metric: args.metric, median: stats.median, lowest: rows.slice(0, n), highest: rows.slice(-n).reverse() };
    }

    case "compare_maps": {
      const extra = sectionArgs(args.sections);
      const out = {};
      for (const m of args.maps) {
        const data = await runAnalyze(m, extra);
        const row = {};
        for (const metric of args.metrics) row[metric] = pluck(data, metric);
        out[data.map || path.basename(m, ".bsp")] = row;
      }
      return out;
    }

    default:
      throw new Error("unknown tool: " + name);
  }
}

// ---------------------------------------------------------------- jsonrpc

let buffer = "";
process.stdin.on("data", chunk => {
  buffer += chunk;
  let nl;
  while ((nl = buffer.indexOf("\n")) >= 0) {
    const line = buffer.slice(0, nl).trim();
    buffer = buffer.slice(nl + 1);
    if (line) handle(line);
  }
});

function send(msg) {
  process.stdout.write(JSON.stringify(msg) + "\n");
}

async function handle(line) {
  let req;
  try { req = JSON.parse(line); } catch (e) { return; }

  const reply = (result) => { if (req.id !== undefined) send({ jsonrpc: "2.0", id: req.id, result }); };
  const fail = (message) => { if (req.id !== undefined) send({ jsonrpc: "2.0", id: req.id, error: { code: -32000, message } }); };

  try {
    if (req.method === "initialize") {
      return reply({
        protocolVersion: "2024-11-05",
        capabilities: { tools: {} },
        serverInfo: { name: "bspguy-analyze", version: "1.0.0" },
      });
    }
    if (req.method === "tools/list") return reply({ tools: TOOLS });
    if (req.method === "tools/call") {
      const result = await callTool(req.params.name, req.params.arguments || {});
      return reply({ content: [{ type: "text", text: JSON.stringify(result) }] });
    }
    if (req.method && req.method.startsWith("notifications/")) return;
    if (req.id !== undefined) fail("unknown method: " + req.method);
  } catch (e) {
    fail(e.message);
  }
}
