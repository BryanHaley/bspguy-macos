import sys, os, json, time, re
sys.path.insert(0, "tools/bspx")
from bspx import Bsp
from zones import zones
MAPS="/Users/bryan/Downloads/Half-Life 2005 WON/Half-Life/valve/maps"
names=sorted(f[:-4] for f in os.listdir(MAPS) if re.match(r"^c[0-5]a\d.*\.bsp$", f))
out={}; t0=time.time()
for i,nm in enumerate(names,1):
    m=Bsp(os.path.join(MAPS,nm+".bsp"))
    zs=zones(m)
    out[nm]={"n_zones":len(zs),"zones":zs[:14]}
    if i%16==0: print(f"  {i}/{len(names)}  {time.time()-t0:.0f}s", flush=True)
json.dump(out, open("tools/bspx/corpus_zones.json","w"))
print(f"done {len(out)} maps in {time.time()-t0:.0f}s")
