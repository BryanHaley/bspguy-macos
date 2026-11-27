import json, sys
u=json.load(open("tools/bspx/corpus_uv.json"))
z=json.load(open("tools/bspx/corpus_zones.json"))
p=json.load(open("tools/bspx/probes.json"))
PK=["play","reach","bridges","open","ceil","sight","sky","crouch","jump"]
INVIS={"aaatrigger","clip","origin","null","hint","skip","sky"}

def digest(nm):
    m=u[nm]; L=[]
    pr=dict(zip(PK,p[nm]))
    tot=m["total_area"]
    L.append(f"### {nm}  faces={m['faces']} models={m['models']} tex={len(m['textures'])} "
             f"area={tot/1e6:.1f}M  ws={100*m['ws_area']/tot:.0f}%area/{100*m['ws_faces']/m['faces']:.0f}%faces")
    L.append(f"  probe: playable {pr['play']}% (reach {pr['reach']}, bridges {pr['bridges']}) "
             f"open={pr['open']} ceil={pr['ceil']} sight={pr['sight']} sky={pr['sky']}% "
             f"crouch={pr['crouch']} jump={pr['jump']}")
    o=m["orient_area"]; ot=sum(o.values())
    L.append("  orient: " + " ".join(f"{k} {100*v/ot:.0f}%" for k,v in sorted(o.items(),key=lambda x:-x[1])))
    sc=m["scale_top"]; sf=sum(x[1] for x in sc)
    L.append("  UV: " + "  ".join(f"{k}={100*n/m['faces']:.0f}%" for k,n,a in sc[:5]))
    zz=z[nm]["zones"]
    L.append(f"  zones({z[nm]['n_zones']}):")
    for i,zn in enumerate(zz[:8],1):
        ft=zn["floor_tex"][0][0] if zn["floor_tex"] else "-"
        wt="/".join(t for t,_ in zn["wall_tex"][:2]) or "-"
        ct=zn["ceil_tex"][0][0] if zn["ceil_tex"] else "-"
        h=f"{zn['height']:.0f}" if zn["height"] else "sky"
        L.append(f"    {i}. {zn['span'][0]:.0f}x{zn['span'][1]:.0f} h={h} z={zn['z_floor']:.0f} "
                 f"foot={zn['footprint_mu2']/1000:.0f}k  flr={ft} | wall={wt} | ceil={ct}")
    ec=m["ent_classes"]
    vis=[(c,d) for c,d in ec.items() if not c.startswith("trigger_")]
    L.append("  brush ents: " + ", ".join(
        f"{c}({d['models']}m/{d['faces']}f)" for c,d in
        sorted(vis,key=lambda x:-x[1]["faces"])[:9]))
    for c,d in sorted(vis,key=lambda x:-x[1]["faces"])[:3]:
        tt=", ".join(f"{t}" for t,_ in d["top_tex"][:3])
        L.append(f"    {c}: {tt}")
    tx=sorted(m["textures"].items(), key=lambda x:-x[1]["area"])
    L.append("  textures (top 14):")
    for n,t in tx[:14]:
        if not t["orient"]: continue
        oo=max(t["orient"].items(),key=lambda x:x[1])
        opct=100*oo[1]/sum(t["orient"].values())
        s=t["scales"][0][0] if t["scales"] else "?"
        ent=100*t["ent_area"]/max(t["area"],1)
        L.append(f"    {n:<22} {t['pct']:5.1f}% f={t['faces']:<5d} {t['size'][0]}x{t['size'][1]:<4d} "
                 f"{oo[0][:4]}{opct:.0f}% sc={s} ent={ent:.0f}%")
    return "\n".join(L)

if __name__=="__main__":
    if sys.argv[1:] and sys.argv[1]=="--all":
        open("tools/bspx/digests.txt","w").write("\n\n".join(digest(n) for n in sorted(u)))
        print("wrote digests.txt")
    else:
        for n in sys.argv[1:]: print(digest(n)); print()
