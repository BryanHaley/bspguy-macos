"""Segment a BSP into spatial zones (rooms / halls / corridors) by
connected-component labelling of worldspawn floor faces on an XY grid,
split by height band, then describe each zone's material scheme."""
import sys, os, math
from collections import defaultdict, deque
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from bspx import Bsp

def centroid(vs):
    n=len(vs); return (sum(v[0] for v in vs)/n, sum(v[1] for v in vs)/n, sum(v[2] for v in vs)/n)

def zones(m, cell=64, zband=96, min_area=6000):
    fm = m.face_model()
    cells = defaultdict(lambda: {"area":0.0,"tex":defaultdict(float),"z":0.0,"n":0})
    for fi in range(len(m.faces)):
        if fm[fi] != 0: continue
        if m.face_orient(fi) != "floor": continue
        vs = m.face_verts(fi)
        if len(vs) < 3: continue
        a = m.face_area(fi)
        if a <= 0: continue
        cx, cy, cz = centroid(vs)
        key = (int(cx//cell), int(cy//cell), int(cz//zband))
        c = cells[key]
        c["area"] += a; c["tex"][m.face_texture(fi)[0]] += a
        c["z"] += cz*a; c["n"] += 1
    for c in cells.values():
        c["z"] /= max(c["area"], 1e-9)

    # connected components over 8-neighbour XY + adjacent z-band
    seen, comps = set(), []
    for k in cells:
        if k in seen: continue
        q, comp = deque([k]), []
        seen.add(k)
        while q:
            x,y,z = q.popleft(); comp.append((x,y,z))
            for dx in (-1,0,1):
                for dy in (-1,0,1):
                    for dz in (-1,0,1):
                        nk=(x+dx,y+dy,z+dz)
                        if nk in cells and nk not in seen:
                            seen.add(nk); q.append(nk)
        comps.append(comp)

    # describe
    ceil_by_cell = defaultdict(list); wall_by_cell = defaultdict(list)
    for fi in range(len(m.faces)):
        if fm[fi] != 0: continue
        o = m.face_orient(fi)
        if o == "floor": continue
        vs = m.face_verts(fi)
        if len(vs) < 3: continue
        cx, cy, cz = centroid(vs)
        k2 = (int(cx//cell), int(cy//cell))
        (ceil_by_cell if o=="ceiling" else wall_by_cell)[k2].append(
            (m.face_texture(fi)[0], m.face_area(fi), cz))

    out=[]
    for comp in comps:
        area = sum(cells[k]["area"] for k in comp)
        if area < min_area: continue
        tex=defaultdict(float)
        for k in comp:
            for t,a in cells[k]["tex"].items(): tex[t]+=a
        xs=[k[0] for k in comp]; ys=[k[1] for k in comp]
        zs=[cells[k]["z"] for k in comp]
        xy={(k[0],k[1]) for k in comp}
        ct=defaultdict(float); wt=defaultdict(float); ch=[]
        for k2 in xy:
            for t,a,cz in ceil_by_cell.get(k2,[]): ct[t]+=a; ch.append(cz)
            for t,a,cz in wall_by_cell.get(k2,[]): wt[t]+=a
        fz=sum(zs)/len(zs)
        out.append({
            "cells": len(comp), "footprint_mu2": len(xy)*cell*cell, "floor_area": area,
            "bbox": [min(xs)*cell, min(ys)*cell, max(xs)*cell+cell, max(ys)*cell+cell],
            "span": [(max(xs)-min(xs)+1)*cell, (max(ys)-min(ys)+1)*cell],
            "z_floor": fz,
            "height": (sum(ch)/len(ch)-fz) if ch else None,
            "floor_tex": sorted(tex.items(), key=lambda x:-x[1])[:3],
            "wall_tex":  sorted(wt.items(), key=lambda x:-x[1])[:4],
            "ceil_tex":  sorted(ct.items(), key=lambda x:-x[1])[:3],
        })
    return sorted(out, key=lambda z:-z["footprint_mu2"])

if __name__ == "__main__":
    MAPS="/Users/bryan/Downloads/Half-Life 2005 WON/Half-Life/valve/maps"
    for nm in sys.argv[1:]:
        m=Bsp(os.path.join(MAPS,nm+".bsp")); zs=zones(m)
        print(f"\n=== {nm}: {len(zs)} zones >= 6000 mu2 ===")
        for i,z in enumerate(zs[:9],1):
            ft=z["floor_tex"][0][0] if z["floor_tex"] else "-"
            wt=", ".join(t for t,_ in z["wall_tex"][:2])
            h=f"{z['height']:.0f}" if z["height"] else "open"
            print(f" {i}. {z['span'][0]:5.0f}x{z['span'][1]:<5.0f} h={h:>5s} z={z['z_floor']:7.0f} "
                  f"foot={z['footprint_mu2']:8.0f}  floor={ft:<18s} walls={wt}")
