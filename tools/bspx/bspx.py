"""Read-only GoldSrc BSP v30 reader for data the bspguy analyser does not expose:
per-face texinfo (UV scale / shift), plane normals -> surface orientation,
model membership (worldspawn vs brush entity), and the complete texture list."""
import struct, math, os
from collections import defaultdict

L_ENTITIES,L_PLANES,L_TEXTURES,L_VERTICES,L_VIS,L_NODES,L_TEXINFO,L_FACES,\
L_LIGHTING,L_CLIPNODES,L_LEAVES,L_MARKSURF,L_EDGES,L_SURFEDGES,L_MODELS = range(15)

class Bsp:
    def __init__(self, path):
        self.path = path
        self.name = os.path.splitext(os.path.basename(path))[0]
        b = open(path,"rb").read(); self.b = b
        ver, = struct.unpack_from("<i", b, 0)
        if ver != 30: raise ValueError(f"{path}: BSP v{ver}, expected 30")
        self.lumps = [struct.unpack_from("<ii", b, 4+8*i) for i in range(15)]
        self._planes(); self._texinfo(); self._textures()
        self._verts(); self._edges(); self._surfedges(); self._faces(); self._models()

    def _lump(self, i):
        off, ln = self.lumps[i]; return self.b[off:off+ln]

    def _planes(self):
        d = self._lump(L_PLANES)
        self.planes = [struct.unpack_from("<ffffi", d, 20*i) for i in range(len(d)//20)]

    def _texinfo(self):
        d = self._lump(L_TEXINFO)
        self.texinfo = [struct.unpack_from("<8f2i", d, 40*i) for i in range(len(d)//40)]

    def _textures(self):
        d = self._lump(L_TEXTURES)
        self.textures = []
        if not d: return
        n, = struct.unpack_from("<I", d, 0)
        offs = struct.unpack_from(f"<{n}i", d, 4)
        for o in offs:
            if o < 0 or o+40 > len(d): self.textures.append(("?",0,0)); continue
            raw = d[o:o+16]; nm = raw.split(b"\0")[0].decode("latin-1")
            w,h = struct.unpack_from("<II", d, o+16)
            self.textures.append((nm,w,h))

    def _verts(self):
        d = self._lump(L_VERTICES)
        self.verts = [struct.unpack_from("<fff", d, 12*i) for i in range(len(d)//12)]

    def _edges(self):
        d = self._lump(L_EDGES)
        self.edges = [struct.unpack_from("<HH", d, 4*i) for i in range(len(d)//4)]

    def _surfedges(self):
        d = self._lump(L_SURFEDGES)
        self.surfedges = list(struct.unpack_from(f"<{len(d)//4}i", d, 0)) if d else []

    def _faces(self):
        d = self._lump(L_FACES)
        self.faces = [struct.unpack_from("<HHIHH4BI", d, 20*i) for i in range(len(d)//20)]

    def _models(self):
        d = self._lump(L_MODELS)
        self.models = [struct.unpack_from("<9f7i", d, 64*i) for i in range(len(d)//64)]

    # ---- derived -------------------------------------------------------
    def face_verts(self, fi):
        _,_,fe,ne,*_ = self.faces[fi]
        out = []
        for k in range(ne):
            se = self.surfedges[fe+k]
            a,b = self.edges[abs(se)]
            out.append(self.verts[a if se >= 0 else b])
        return out

    def face_area(self, fi):
        v = self.face_verts(fi)
        if len(v) < 3: return 0.0
        ax,ay,az = v[0]; tot = [0.0,0.0,0.0]
        for i in range(1, len(v)-1):
            bx,by,bz = v[i]; cx,cy,cz = v[i+1]
            ux,uy,uz = bx-ax, by-ay, bz-az
            wx,wy,wz = cx-ax, cy-ay, cz-az
            tot[0] += uy*wz-uz*wy; tot[1] += uz*wx-ux*wz; tot[2] += ux*wy-uy*wx
        return 0.5*math.sqrt(sum(c*c for c in tot))

    def face_normal(self, fi):
        ip, side = self.faces[fi][0], self.faces[fi][1]
        nx,ny,nz,_,_ = self.planes[ip]
        return (-nx,-ny,-nz) if side else (nx,ny,nz)

    def face_orient(self, fi):
        _,_,nz = self.face_normal(fi)
        if nz >  0.707: return "floor"
        if nz < -0.707: return "ceiling"
        return "wall"

    def face_texinfo(self, fi):
        return self.texinfo[self.faces[fi][4]]

    def face_texture(self, fi):
        mip = self.face_texinfo(fi)[8]
        return self.textures[mip] if 0 <= mip < len(self.textures) else ("?",0,0)

    def face_uv(self, fi):
        """returns (scale_s, scale_t, shift_s, shift_t, rotated) — scale in
        world-units-per-texel; 1.0 means the texture maps 1:1."""
        t = self.face_texinfo(fi)
        sx,sy,sz,ss, tx,ty,tz,ts = t[0],t[1],t[2],t[3],t[4],t[5],t[6],t[7]
        ls = math.sqrt(sx*sx+sy*sy+sz*sz); lt = math.sqrt(tx*tx+ty*ty+tz*tz)
        scale_s = (1.0/ls) if ls > 1e-9 else 0.0
        scale_t = (1.0/lt) if lt > 1e-9 else 0.0
        # axis-aligned if each basis vector lies on a world axis
        def aligned(x,y,z):
            m = max(abs(x),abs(y),abs(z))
            return m > 1e-6 and sum(1 for c in (x,y,z) if abs(c) > 1e-4*m) == 1
        rot = not (aligned(sx,sy,sz) and aligned(tx,ty,tz))
        return scale_s, scale_t, ss, ts, rot

    def face_model(self):
        """face index -> model index (0 = worldspawn)"""
        m = [0]*len(self.faces)
        for mi, mo in enumerate(self.models):
            first, cnt = mo[14], mo[15]
            for f in range(first, min(first+cnt, len(self.faces))): m[f] = mi
        return m

    def entities(self):
        raw = self._lump(L_ENTITIES).split(b"\0")[0].decode("latin-1", "replace")
        ents, cur = [], None
        for line in raw.splitlines():
            line = line.strip()
            if line == "{": cur = {}
            elif line == "}":
                if cur is not None: ents.append(cur)
                cur = None
            elif cur is not None and line.startswith('"'):
                p = line.split('"')
                if len(p) >= 5: cur[p[1]] = p[3]
        return ents
