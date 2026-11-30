"""Read the visible MO2/flat Data tree and index the winning appearance records."""
from functools import lru_cache
import json
from pathlib import Path, PureWindowsPath
import os
import re
import struct
import zlib

TYPES = {b"ARMO", b"ARMA", b"WEAP", b"TXST", b"HAIR", b"EYES", b"HDPT", b"RACE", b"FLST"}
DEFAULT_BSA = ["Fallout - Meshes.bsa", "Fallout - Textures.bsa", "Fallout - Textures2.bsa"]


def ref(s):
    if s=="0": return ""
    match=re.fullmatch(r"@([^/\\:\t]+):([0-9a-fA-F]{1,8})",s)
    if not match: raise ValueError("Incomplete equipment reference")
    return f"{match[1].lower()}:{int(match[2],16):06x}"


def read_report(line):
    fields = line.strip().split("\t")
    if (len(fields) < 29 or fields[0] not in ("1", "2", "3") or fields[-1] != "90210"
            or fields[1] not in ("0", "1") or fields[2] not in ("0", "1")):
        raise ValueError("Incomplete equipment report")
    start = {"1": 8, "2": 9, "3": 10}[fields[0]]
    mods = int(fields[8]) if start >= 9 else 0
    if len(fields) < start + 21 or not 0 <= mods <= 7:
        raise ValueError("Incomplete equipment slots or invalid weapon mods")
    face_tag = ""
    if start == 10:
        face_tag = fields[9].removeprefix("$")
        if face_tag and not re.fullmatch("[0-9a-f]{16}", face_tag):
            raise ValueError("Invalid face report identity")
    def unique_refs(values):
        return list(dict.fromkeys(item for item in map(ref, values) if item))
    return dict(female=fields[1]=="1", drawn=fields[2]=="1", color=int(fields[3]) & 0xffffff,
                race=ref(fields[4]), hair=ref(fields[5]), eyes=ref(fields[6]), weapon=ref(fields[7]),
                weapon_mods=mods, face_tag=face_tag, worn=unique_refs(fields[start:start+20]),
                headparts=unique_refs(fields[start+20:-1]))


def lines(path):
    return [s.strip() for s in path.read_text(encoding="utf-8-sig").splitlines()
            if s.strip() and not s.lstrip().startswith("#")]


def virtual_name(path):
    p = PureWindowsPath(path)
    if not p.parts or p.drive or p.root or ".." in p.parts:
        raise ValueError(f"Invalid game asset path: {path!r}")
    return str(p).lower()


@lru_cache(maxsize=8192)
def child(directory, name):
    direct = directory / name
    if direct.exists() or os.name == "nt":
        return direct
    return next((p for p in directory.iterdir() if p.name.lower() == name.lower()), direct) if directory.is_dir() else direct


class GameFiles:
    def __init__(self, data, profile=None, plugins=None):
        self.data = Path(data)
        self.roots = [self.data]
        self.profile = Path(profile) if profile else None
        if self.profile:
            profile = self.profile
            instance = profile.parent.parent
            self.roots = [instance/"overwrite"] + [instance/"mods"/s[1:] for s in lines(profile/"modlist.txt") if s.startswith("+")] + self.roots
            active = lines(profile/"plugins.txt")
            starred = any(s.startswith("*") for s in active)
            enabled = {s.lstrip("*").lower() for s in active if not starred or s.startswith("*")}
            order = lines(profile/"loadorder.txt") if (profile/"loadorder.txt").exists() else active
            plugins = [s.lstrip("*") for s in order if s.lstrip("*").lower() in enabled or s.lower()=="falloutnv.esm"]
        if not plugins:
            raise ValueError("Provide the active profile or its ordered plugin list.")
        self.plugins = plugins
        self.archives = None

    @lru_cache(maxsize=2048)
    def loose(self, path):
        parts = PureWindowsPath(virtual_name(path)).parts
        for root in self.roots:
            file = root
            for part in parts:
                file = child(file, part)
                if not file.exists():
                    break
            else:
                if file.is_file():
                    return file
        return None

    def mount_archives(self):
        from .prepare_avatar import Archive
        visible = {}
        for root in self.roots:
            if root.is_dir():
                for path in root.iterdir():
                    if path.suffix.lower()==".bsa":
                        visible.setdefault(path.name.lower(), path)
        ordered = []
        for plugin in reversed(self.plugins):
            stem = Path(plugin).stem.lower()
            ordered.extend(sorted((n for n in visible if n==stem+".bsa" or n.startswith(stem+" - "))))
        if self.profile:
            enabled_archives = self.profile / "archives.txt"
            if enabled_archives.is_file():
                ordered.extend(n.lower() for n in lines(enabled_archives))
            ini_archives = []
            for name in ("Fallout.ini", "FalloutCustom.ini"):
                ini = child(self.profile, name.lower())
                if ini.is_file():
                    for line in ini.read_text(encoding="cp1252").splitlines():
                        key, _, value = line.partition("=")
                        if key.strip().lower() == "sarchivelist":
                            ini_archives = [n.strip().lower() for n in value.split(",")]
            ordered.extend(ini_archives)
        ordered.extend(n.lower() for n in DEFAULT_BSA)
        self.archives = [Archive(visible[n]) for n in dict.fromkeys(ordered)
                         if n in visible and not any(s in n for s in ("voice","sound",".nam"," - music","invalidation"))]

    def read(self, name):
        name = virtual_name(name)
        loose = self.loose(name)
        if loose:
            return loose.read_bytes()
        if self.archives is None:
            self.mount_archives()
        key = name.encode("cp1252")
        for archive in self.archives:
            if key in archive.index:
                return archive.read(name)
        raise FileNotFoundError(name)


def text(data):
    return data.rstrip(b"\0").decode("cp1252", errors="replace")


def fields(data):
    pos, extended = 0, None
    while pos < len(data):
        tag, size = struct.unpack_from("<4sH", data, pos)
        pos += 6
        if tag == b"XXXX":
            if size != 4: raise ValueError("Invalid XXXX length")
            extended, = struct.unpack_from("<I", data, pos)
            pos += size
            continue
        size = extended if extended is not None else size
        extended = None
        if pos+size > len(data): raise ValueError("Truncated subrecord")
        yield tag, data[pos:pos+size]
        pos += size


def records(stream, end, inside=False):
    while stream.tell()<end:
        at = stream.tell()
        head = stream.read(24)
        tag, size, flags, form = struct.unpack_from("<4sIII",head)
        stop = at+size if tag==b"GRUP" else at+24+size
        if not at+24<=stop<=end: raise ValueError("Invalid plugin record bounds")
        if tag==b"GRUP" and (inside or head[8:12] in TYPES):
            yield from records(stream,stop,True)
        elif tag in TYPES or tag==b"TES4":
            data = stream.read(size)
            if flags & 0x40000: data=zlib.decompress(data[4:])
            yield tag,form,flags,list(fields(data))
        stream.seek(stop)


def build_catalog(game):
    result={}
    for plugin in game.plugins:
        path=game.loose(plugin)
        if not path: raise FileNotFoundError(plugin)
        with path.open("rb") as stream:
            masters=[]
            def key(form):
                return f"{masters[form>>24].lower()}:{form&0xffffff:06x}"
            for tag,form,flags,items in records(stream,path.stat().st_size):
                if tag==b"TES4":
                    masters=[text(v) for k,v in items if k==b"MAST"]+[plugin]
                    continue
                ident=key(form)
                if flags & 0x20:
                    result.pop(ident,None)
                    continue
                f=dict(items)
                row={"type":tag.decode(),"name":text(f.get(b"FULL",f.get(b"EDID",b"")))}
                if tag==b"TXST":
                    row["diffuse"]=text(f.get(b"TX00",b""))
                elif tag==b"FLST":
                    row["entries"] = [key(int.from_bytes(v, "little")) for k, v in items if k == b"LNAM" and len(v) == 4 and any(v)]
                elif tag==b"RACE":
                    group=sex=index=None
                    paths={}
                    face={}
                    for k,v in items:
                        if k in (b"NAM0",b"NAM1",b"NAM2"): group={b"NAM0":"head",b"NAM1":"body"}.get(k); sex=index=None
                        elif k in (b"MNAM",b"FNAM"): sex="f" if k==b"FNAM" else "m"; index=None
                        elif sex and k in (b"FGGS", b"FGGA", b"FGTS"):
                            count = 30 if k == b"FGGA" else 50
                            if len(v) == count*4:
                                face.setdefault(sex, {})[k.decode()] = struct.unpack(f"<{count}f", v)
                        elif k==b"INDX" and len(v)==4: index=int.from_bytes(v,"little")
                        elif group and sex and index is not None and k in (b"MODL",b"ICON"):
                            paths.setdefault(f"{sex}-{group}-{index}",{})["mesh" if k==b"MODL" else "texture"]=text(v)
                    row["parts"]=paths
                    row["face"]=face
                else:
                    row["mesh"]=text(f.get(b"MODL",b""))
                    row["female"]=text(f.get(b"MOD3",b"")) if tag in (b"ARMO",b"ARMA") else ""
                    row["mask"]=int.from_bytes(f.get(b"BMDT",b"")[:4],"little")
                    if tag == b"WEAP":
                        row["mod_meshes"] = {str(i): text(f[k]) for i in range(1, 8)
                                             if (k := f"MWD{i}".encode()) in f and text(f[k])}
                    if tag == b"ARMO" and any(f.get(b"BIPL", b"")):
                        row["addons"] = key(int.from_bytes(f[b"BIPL"], "little"))
                    if tag in (b"HAIR",b"EYES"): row["texture"]=text(f.get(b"ICON",b""))
                    for field,dest in ((b"MODS","swaps"),(b"MO3S","female_swaps")):
                        data=f.get(field)
                        if not data: continue
                        n,=struct.unpack_from("<I",data); pos=4; swaps=[]
                        for _ in range(n):
                            size,=struct.unpack_from("<I",data,pos); pos+=4
                            shape=text(data[pos:pos+size]);pos+=size
                            tx,index=struct.unpack_from("<II",data,pos);pos+=8
                            if tx: swaps.append([index,shape.lower(),key(tx)])
                        row[dest]=swaps
                result[ident]=row
    return result


def atomic_json(path, obj):
    path.parent.mkdir(parents=True, exist_ok=True)
    from tempfile import NamedTemporaryFile
    with NamedTemporaryFile("w", dir=path.parent, delete=False, encoding="utf8") as f:
        tmp=Path(f.name)
        try: json.dump(obj,f,separators=(",",":"),allow_nan=False)
        except BaseException:
            f.close();tmp.unlink(missing_ok=True);raise
    try: tmp.replace(path)
    finally: tmp.unlink(missing_ok=True)
