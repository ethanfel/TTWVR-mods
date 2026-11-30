"""Read the stock mesh geometry and texture names used to fit the open cover."""
import struct
import zlib
from pathlib import Path
from assets import N

class MeshArchive:
    def __init__(self,path):
        self.path=path; self.entries={}
        with path.open("rb") as f:
            magic,version,offset,flags,folders,files,_,name_bytes,_=struct.unpack("<4s8I",f.read(36))
            if magic!=b"BSA\0" or version!=104:raise ValueError(path)
            self.flags=flags
            f.seek(offset)
            counts=[struct.unpack("<QII",f.read(16))[1] for _ in range(folders)]
            ordered=[]
            for count in counts:
                length=f.read(1)[0]
                directory=f.read(length).rstrip(b"\0").decode("cp1252").lower()
                for _ in range(count):
                    _,size,where=struct.unpack("<QII",f.read(16))
                    ordered.append((directory,size,where))
            names=f.read(name_bytes).split(b"\0")
            for (directory,size,where),name in zip(ordered,names):
                self.entries[directory+"\\"+name.decode("cp1252").lower()]=(size,where)
    def read(self,key):
        size,off=self.entries[key]
        with self.path.open("rb") as f:
            f.seek(off);raw=f.read(size&0x3fffffff)
        if self.flags&0x100:raw=raw[raw[0]+1:]
        return zlib.decompress(raw[4:]) if bool(size&0x40000000)!=bool(self.flags&4) else raw

def inspect_model(raw):
    from io import BytesIO
    nif=N.Data();nif.read(BytesIO(raw))
    rows=[]
    for obj in nif.get_global_iterator():
        if not isinstance(obj,N.NiTriBasedGeom) or not obj.data or not obj.data.has_vertices:continue
        tex=next((p.texture_set.textures[0].decode("cp1252") for p in obj.properties if isinstance(p,N.BSShaderPPLightingProperty) and p.texture_set),None)
        if not tex:continue
        verts=obj.data.vertices; uv=obj.data.uv_sets[0]
        matrix=obj.get_transform(nif.roots[0]); coords=[(v*matrix).as_list() for v in verts]; mins=[min(v[i] for v in coords) for i in range(3)];maxs=[max(v[i] for v in coords) for i in range(3)]
        if not uv:continue
        top=[i for i,(x,y,z) in enumerate(coords) if z>maxs[2]-.12]
        if not top:top=list(range(len(uv)))
        crop=tuple(round(f,4) for f in (min(uv[i].u for i in top),max(uv[i].u for i in top),min(uv[i].v for i in top),max(uv[i].v for i in top)))
        rows.append((obj.name.decode("cp1252"),tuple(round((b-a)/2,3) for a,b in zip(mins,maxs)),tex,crop))
    return rows
