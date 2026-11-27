import sys, os, json, math, re
from collections import defaultdict
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bspx import Bsp

MAPS = "/Users/bryan/Downloads/Half-Life 2005 WON/Half-Life/valve/maps"
names = sorted(f[:-4] for f in os.listdir(MAPS)
               if re.match(r"^c[0-5]a\d.*\.bsp$", f))

def q(v):  # snap near-integers so 0.9999998 reads as 1.0
    r = round(v, 4)
    return round(r, 2) if abs(r - round(r, 2)) < 1e-3 else r

out = {}
for nm in names:
    m = Bsp(os.path.join(MAPS, nm + ".bsp"))
    fm = m.face_model()
    ents = m.entities()
    model_class = {}
    for e in ents:
        mdl = e.get("model", "")
        if mdl.startswith("*"):
            try: model_class[int(mdl[1:])] = e.get("classname", "?")
            except ValueError: pass

    tex = defaultdict(lambda: {"faces":0,"area":0.0,"size":None,
                               "orient":defaultdict(float),"orient_n":defaultdict(int),
                               "scales":defaultdict(int),"ws_area":0.0,"ent_area":0.0,
                               "rot":0,"shifts":defaultdict(int)})
    orient_area = defaultdict(float)
    scale_hist  = defaultdict(int)
    scale_area  = defaultdict(float)
    ent_prof    = defaultdict(lambda: {"models":set(),"faces":0,"area":0.0,
                                       "tex":defaultdict(float)})
    ws_area = ent_area = total = 0.0
    rot_faces = 0

    for fi in range(len(m.faces)):
        name, w, h = m.face_texture(fi)
        a  = m.face_area(fi)
        o  = m.face_orient(fi)
        ss, ts, shs, sht, rot = m.face_uv(fi)
        mi = fm[fi]
        t = tex[name]
        t["faces"] += 1; t["area"] += a; t["size"] = [w, h]
        t["orient"][o] += a; t["orient_n"][o] += 1
        key = f"{q(ss)}x{q(ts)}"
        t["scales"][key] += 1
        scale_hist[key] += 1; scale_area[key] += a
        t["shifts"][int(shs) % 16 == 0 and int(sht) % 16 == 0] += 1
        if rot: t["rot"] += 1; rot_faces += 1
        orient_area[o] += a; total += a
        if mi == 0:
            ws_area += a; t["ws_area"] += a
        else:
            ent_area += a; t["ent_area"] += a
            cls = model_class.get(mi, "unknown")
            p = ent_prof[cls]
            p["models"].add(mi); p["faces"] += 1; p["area"] += a; p["tex"][name] += a

    def top_scales(d, k=6):
        return sorted(d.items(), key=lambda x: -x[1])[:k]

    out[nm] = {
        "faces": len(m.faces), "models": len(m.models), "total_area": total,
        "ws_area": ws_area, "ent_area": ent_area,
        "ws_faces": sum(1 for x in fm if x == 0),
        "ent_faces": sum(1 for x in fm if x),
        "rot_faces": rot_faces,
        "orient_area": dict(orient_area),
        "scale_top": [[k, v, scale_area[k]] for k, v in top_scales(scale_hist, 10)],
        "textures": {
            n: {"faces": d["faces"], "area": d["area"], "pct": 100*d["area"]/total,
                "size": d["size"], "orient": dict(d["orient"]),
                "orient_n": dict(d["orient_n"]),
                "scales": top_scales(d["scales"], 4),
                "ws_area": d["ws_area"], "ent_area": d["ent_area"],
                "rot": d["rot"],
                "grid16_pct": 100*d["shifts"][True]/max(1, d["faces"])}
            for n, d in tex.items()},
        "ent_classes": {
            c: {"models": len(p["models"]), "faces": p["faces"], "area": p["area"],
                "top_tex": sorted(p["tex"].items(), key=lambda x: -x[1])[:6]}
            for c, p in ent_prof.items()},
    }
    print(f"{nm:9s} faces={len(m.faces):6d} tex={len(tex):4d} ws={100*ws_area/total:4.1f}%", flush=True)

json.dump(out, open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "corpus_uv.json"), "w"))
print("\nwrote corpus_uv.json for", len(out), "maps")
