"""Build the three activation scripts, books and native skill-award records."""
import struct
import zlib
from collections import defaultdict

def u32(i):
    return struct.pack("<I", i)

def cstr(s):
    return s.encode("cp1252") + b"\0"

def record(tag, number, fields):
    body = b"".join(struct.pack("<4sH", k, len(v)) + v for k, v in fields)
    return struct.pack("<4sIIIIHH", tag, len(body), 0, number, 0, 15, 0) + body

def inventory_records(path, ids):
    found = {}
    with path.open("rb") as src:
        while h := src.read(24):
            tag, size, flags, form = struct.unpack_from("<4sIII", h)
            if tag == b"GRUP":
                if h[8:12] not in (b"BOOK", b"MISC"):
                    src.seek(size-24, 1)
                continue
            if form not in ids:
                src.seek(size, 1)
                continue
            body = src.read(size)
            if flags & 0x40000:
                body = zlib.decompress(body[4:])
            fields = {}
            pos = 0
            while pos < len(body):
                key, length = struct.unpack_from("<4sH", body, pos)
                fields[key] = body[pos+6:pos+6+length]
                pos += length+6
            if fields.keys() - {b"EDID",b"FULL",b"OBND",b"MODL",b"ICON",b"MICO",b"MODT",b"MODS",b"DATA",b"DESC"}:
                raise ValueError(f"Unexpected fields in {form:08x}; review this edition")
            found[form] = tag, fields
    return found

OWN = 0x1000000
REQUEST = OWN + 0x800

def activation(slot):
    # Vanilla object script: begin OnEquip player / set RBRRequest to N / end.
    name = f"RBROpen{slot}"
    rhs = f" {slot}".encode("ascii")
    operands = b"G\x02\x00" + struct.pack("<H", len(rhs)) + rhs
    assign = struct.pack("<HH", 0x15, len(operands)) + operands
    block = struct.pack("<HHHIH", 0x10, 11, 4, len(assign)+4, 1) + b"r\x01\0"
    code = u32(0x1d) + block + assign + u32(0x11)
    return [(b"EDID",cstr(name)),(b"SCHR",struct.pack("<4I2H",0,2,len(code),0,0,1)),
            (b"SCDA",code),(b"SCTX",f"scn {name}\r\nbegin OnEquip player\r\n set RBRRequest to {slot}\r\nend\r\n".encode()),
            (b"SCRO",u32(0x14)),(b"SCRO",u32(REQUEST))]

def build(catalog, master, patches, enable_skills=True):
    ids = {b["form"] for b in catalog}
    originals = inventory_records(master, ids)
    global OWN, REQUEST
    masters=[master.name]
    for path in (master,*patches):
        forwarded=inventory_records(path,ids) if path!=master else originals
        with path.open("rb") as src:
            header=src.read(24)
            body=src.read(struct.unpack_from("<I",header,4)[0])
        pos=0; source_masters=[]
        while pos<len(body):
            field,n=struct.unpack_from("<4sH",body,pos);pos+=6
            if field==b"MAST":source_masters.append(body[pos:pos+n].rstrip(b"\\0").decode("cp1252"))
            pos+=n
        source_masters.append(path.name)
        for _,fields in forwarded.values():
            if b"MODS" not in fields:continue
            swaps=bytearray(fields[b"MODS"]);pos=4
            for _ in range(struct.unpack_from("<I",swaps)[0]):
                pos+=4+struct.unpack_from("<I",swaps,pos)[0]
                old=struct.unpack_from("<I",swaps,pos)[0]
                if old:
                    origin=source_masters[old>>24]
                    if origin not in masters:masters.append(origin)
                    struct.pack_into("<I",swaps,pos,(masters.index(origin)<<24)|(old&0xffffff))
                pos+=8
            if pos!=len(swaps):raise ValueError("Unexpected alternate texture layout")
            fields[b"MODS"]=bytes(swaps)
        originals.update(forwarded)
    OWN=len(masters)<<24
    REQUEST=OWN+0x800
    groups = defaultdict(list)
    def add(tag, number, fields):
        groups[tag].append(record(tag, number, fields))
    add(b"GLOB", REQUEST, [(b"EDID",cstr("RBRRequest")),(b"FNAM",b"s"),(b"FLTV",bytes(4))])
    for book in catalog:
        slot = book["slot"]
        form = book["form"]
        tag, vanilla = originals[form]
        script_id = OWN+(0x810+slot if slot<=2 else 0x900+4*slot)
        read_id = OWN+(0x820+slot if slot<=2 else 0x902+4*slot)
        read_script_id = OWN+(0x813+slot if slot<=2 else 0x901+4*slot)
        lesson_id = OWN+(0x830+slot if slot<=2 else 0x903+4*slot)
        def reader(fields, script):
            out = []
            for key,value in fields.items():
                if key == b"DATA" and tag == b"BOOK":
                    value = value[:1] + b"\xff" + value[2:]
                if key in (b"DESC",b"DATA") and not any(k == b"SCRI" for k,_ in out):
                    out.append((b"SCRI",u32(script)))
                out.append((key,value))
            return out
        add(b"SCPT", script_id, activation(slot))
        if enable_skills: add(tag, form, reader(vanilla,script_id))
        if tag != b"BOOK":
            continue
        # A genuine teaching BOOK preserves the game's point calculation and
        # Comprehension. It only exists in inventory for the completion call.
        study = vanilla.copy()
        study[b"EDID"] = cstr("RBRLesson"+str(slot))
        add(tag, lesson_id, study.items())
        read = vanilla.copy()
        read[b"EDID"] = cstr("RBRRead"+str(slot))
        read[b"FULL"] = cstr(book["title"]+" (Read)")
        add(b"SCPT", read_script_id, activation(slot+100))
        add(tag, read_id, reader(read,read_script_id))
    count = sum(len(g)+1 for g in groups.values())
    header = record(b"TES4",0,[(b"HEDR",struct.pack("<fII",1.34,count,0x980)),(b"CNAM",cstr("TTWVR Readable Books")),
                              ] + [pair for name in masters for pair in ((b"MAST",cstr(name)),(b"DATA",bytes(8)))])
    for tag in (b"GLOB", b"SCPT", b"BOOK", b"MISC"):
        body = b"".join(groups[tag])
        header += struct.pack("<4sI4sIII",b"GRUP",24+len(body),tag,0,0,0)+body
    return header
