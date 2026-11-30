"""Build TTWVR records against the winning TTW masters; isolate darkness in its own ESP."""
import argparse, collections, math, mmap, struct, zlib
from pathlib import Path
from flare_lists import classify, protected_cell

ORDER="FalloutNV DeadMoney HonestHearts OldWorldBlues LonesomeRoad GunRunnersArsenal Fallout3 Anchorage ThePitt BrokenSteel PointLookout Zeta CaravanPack ClassicPack MercenaryPack TribalPack TaleOfTwoWastelands YUPTTW".split()
ORDER=[n+'.esm' for n in ORDER]
def u32(n):return struct.pack('<I',n)
def string(s):return s.encode('ascii')+b'\0'
def fields(data):
    i=0
    while i<len(data):
        tag,n=struct.unpack_from('<4sH',data,i); i+=6
        if tag==b'XXXX':
            n=struct.unpack_from('<I',data,i)[0];i+=4
            tag,_=struct.unpack_from('<4sH',data,i);i+=6
        yield tag,data[i:i+n];i+=n
def rec(tag,id,entries,flags=0):
    data=b''.join(struct.pack('<4sH',k,len(v))+v for k,v in entries)
    return struct.pack('<4sIIIIHH',tag,len(data),flags,id,0,15,0)+data
def group(label,typ,contents):
    return struct.pack('<4sI4sIII',b'GRUP',24+len(contents),label,typ,0,0)+contents
def header(masters,count,next_id):
    f=[(b'HEDR',struct.pack('<fII',1.34,count,next_id)),(b'CNAM',string('TTWVR Field Lights'))]
    for m in masters:f.extend([(b'MAST',string(m)),(b'DATA',bytes(8))])
    return rec(b'TES4',0,f)
def records(path,tags,*,locations=False):
    with path.open('rb') as f,mmap.mmap(f.fileno(),0,access=mmap.ACCESS_READ) as b:
        n=struct.unpack_from('<I',b,4)[0]
        masters=[v[:-1].decode('ascii') for k,v in fields(b[24:24+n]) if k==b'MAST']+[path.name]
        def walk(first,end,world=0,cell=0):
            i=first
            while i<end:
                k,n,fl,ident=struct.unpack_from('<4sIII',b,i)
                if k==b'GRUP':
                    if ident or b[i+8:i+12] in tags or (locations and b[i+8:i+12] in (b'CELL',b'WRLD')):
                        next_world=fl if ident==1 else world
                        next_cell=fl if ident in (6,8,9,10) else cell
                        yield from walk(i+24,i+n,next_world,next_cell)
                    i+=n;continue
                if k in tags:
                    d=b[i+24:i+24+n];d=zlib.decompress(d[4:]) if fl&0x40000 else d
                    row=(k,ident,fl&~0x40000,list(fields(d)),masters)
                    yield (*row,world,cell) if locations else row
                i+=24+n
        yield from walk(0,len(b))
def canon(i,ms):
    return ([n.lower() for n in ORDER].index(ms[i>>24].lower())<<24)|(i&0xffffff) if i else 0
def subentries(f,updates):
    return [(k,updates.get(k,v)) for k,v in f]
def build(base,out):
    ms=ORDER; own=len(ms)<<24; groups=collections.defaultdict(list)
    bounds=struct.pack('<6h',-3,-8,-3,3,8,3)
    icon=string(r'Interface\Icons\PipboyImages\Items\item_junk.dds')
    def add(tag,key,ed,entries,flags=0):groups[tag].append(rec(tag,own+key,[(b'EDID',string(ed)),*entries],flags))
    def mod(n):return string('FieldLights\\'+n+'.nif')
    for i,key,name,mesh,weight,price in [
        (0x800,'CD4','CD-4 Inspection Torch','Torch',1.2,32),(0x801,'R3','R-3 Road Flare','Flare',.3,5),
        (0x802,'Battery','CD-4 Replacement Battery',None,.15,6),(0x803,'Spent','Spent Road Flare','Spent',.15,0),
        (0x804,'Lit','Burning Road Flare','Burning',.3,1)]:
        model=mod(mesh) if mesh else string(r'Clutter\Junk\9VoltBattery01.NIF')
        add(b'MISC',i,'FL'+key,[(b'OBND',bounds),(b'FULL',string(name)),(b'MODL',model),(b'ICON',icon),(b'DATA',struct.pack('<If',price,weight))])
    for key,ed,name,mesh in [(0x805,'FLPhysicalFlare','R-3 Road Flare','Flare'),(0x806,'FLSpentWorld','Spent Road Flare','Spent')]:
        add(b'MSTT',key,ed,[(b'OBND',bounds),(b'FULL',string(name)),(b'MODL',mod(mesh)),(b'DATA',bytes(1))])
    # Keep the original form ID and type for thrown references in existing saves.
    # The carry bit exposes Fallout's rollover name and the VR target. An empty
    # OnActivate block consumes normal activation, leaving the physical reference.
    body = bytes.fromhex('1d000000 10000800 0200040000000000 11000000')
    add(b'SCPT',0x857,'FLWorldGripOnly',[
        (b'SCHR',struct.pack('<4I2H',0,0,len(body),0,0,1)),(b'SCDA',body),
        (b'SCTX',b'scn FLWorldGripOnly\r\nbegin OnActivate\r\nend\r\n')])
    add(b'LIGH',0x807,'FLGloveFlare',[(b'OBND',bounds),(b'FULL',string('R-3 Road Flare')),(b'MODL',mod('Flare')),(b'SCRI',u32(own+0x857)),
        (b'DATA',struct.pack('<iI4BIffIf',-1,0,0,0,0,0,0x23,1.,90.,0,.23)),(b'FNAM',struct.pack('<f',0.))])
    for i,mesh,name in [(0,'Torch','CD-4 Torch'),(1,'Flare','R-3 Flares')]:
        add(b'STAT',0x810+i,'FLGrip'+mesh,[(b'OBND',bounds),(b'MODL',mod(mesh))])
        tune=bytearray(204);struct.pack_into('<IffBBBB',tune,0,1,1.,0.,8,255,0,0);tune[41]=255
        struct.pack_into('<IIf',tune,52,3,0x41,1.);struct.pack_into('<i',tune,104,38);struct.pack_into('<fi',tune,116,1.,-1)
        add(b'WEAP',0x808+i,'FLHolster'+mesh,[(b'OBND',bounds),(b'FULL',string(name)),(b'MODL',mod(mesh)),(b'ICON',icon),(b'ETYP',u32(3)),(b'WNAM',u32(own+0x810+i)),(b'DATA',struct.pack('<IIfHB',0,100,0,0,0)),(b'DNAM',tune),(b'CRDT',bytes(16)),(b'VNAM',u32(2))],0x400)
    for i,title,file,flags in [(0,'Strike','strike',0x1000),(1,'Hiss','hiss',0x1010)]:
        params=bytearray.fromhex('070a000000100000fa000000640032001400050000000000800000000000000000000000')
        struct.pack_into('<I',params,4,flags)
        add(b'SOUN',0x840+i,'FL'+title,[(b'OBND',bounds),(b'FNAM',string('fx\\FieldLights\\'+file+'.wav')),(b'SNDD',bytes(params))])
    for i,ed,r,rgb,fade in [(0,'Beam',240,(255,237,204),3.8),(1,'Road',540,(255,97,37),3.5),(2,'Low',240,(255,202,137),1.65),(3,'Spill',240,(255,221,171),.95)]:
        add(b'LIGH',0x820+i,'FL'+ed,[(b'OBND',bounds),(b'DATA',struct.pack('<iI4BIffIf',-1,r,*rgb,0,1,1.,90.,0,0.)),(b'FNAM',struct.pack('<f',fade))]+([(b'SNAM',u32(own+0x841))] if i==1 else []))
    parts=[(b'FULL',string('R-3 Road Flares')),(b'DATA',struct.pack('<4I',39,0,0x13b2c1,0x13e11b))]
    for key in (0x31944,0x22105):parts.extend([(b'RCIL',u32(key)),(b'RCQY',u32(1))])
    add(b'RCPE',0x832,'FLRecipe2',parts+[(b'RCOD',u32(own+0x801)),(b'RCQY',u32(3))])
    return groups


def remap(chunk,at,masters):
    return chunk[:at]+u32(canon(struct.unpack_from('<I',chunk,at)[0],masters))+chunk[at+4:]
def placed_supply_cells(base, containers, protected):
    # A location name does not tell us whether it contains maintenance supplies.
    # Follow winning REFR records so moved, replaced and deleted boxes are handled.
    placed={}
    grid={}
    load_order={name.lower():index << 24 for index,name in enumerate(ORDER)}
    for filename in ORDER:
        indices=None
        for tag,raw,flags,entries,masters,world,cell in records(base/filename,{b'CELL',b'REFR'},locations=True):
            if indices is None:indices=[load_order[name.lower()] for name in masters]
            ident=indices[raw >> 24] | (raw & 0xffffff)
            if tag==b'CELL':
                if world:
                    coord=dict(entries).get(b'XCLC')
                    if coord is not None:
                        world_id=indices[world >> 24] | (world & 0xffffff)
                        x,y=struct.unpack_from('<ii',coord)
                        grid[world_id,x,y]=ident
                continue
            data=dict(entries)
            base_id=int.from_bytes(data.get(b'NAME',b''),'little')
            base_index=base_id >> 24
            # Some stock references have an unresolved base from a missing master.
            base_form=indices[base_index] | (base_id & 0xffffff) if base_index<len(indices) else 0
            if flags & 0x20 or not cell or base_form not in containers:
                placed.pop(ident,None)
                continue
            cell_id=indices[cell >> 24] | (cell & 0xffffff)
            placement=cell_id
            # A persistent exterior reference can be stored under the world's
            # persistent cell. Resolve its actual grid square from its position.
            if world and flags & 0x400 and len(data.get(b'DATA',b''))>=8:
                x,y=struct.unpack_from('<ff',data[b'DATA'])
                world_id=indices[world >> 24] | (world & 0xffffff)
                placement=(world_id,math.floor(x/4096),math.floor(y/4096))
            placed[ident]=placement
    cells={grid.get(p) if isinstance(p,tuple) else p for p in placed.values()}
    return cells - protected - {None}

def files(base,out):
    out.mkdir(parents=True,exist_ok=True); groups=build(base,out)
    classifications = {}
    protected=set()
    vendors={}; cells={}; wanted={'JuryStStation02','SLGoodspringsCaveINT'}
    for name in ORDER:
        for tag,raw,flags,fields_,masters in records(base/name,{b'WRLD',b'CELL',b'CONT',b'RACE',b'FACT'}):
            ed=dict(fields_).get(b'EDID',b'').rstrip(b'\0').decode('ascii','replace')
            f = dict(fields_)
            label = f.get(b'FULL',b'').rstrip(b'\0').decode('cp1252','replace')
            ident=canon(raw,masters)
            classifications[ident] = classify(tag,ed,label,f) if not flags & 0x20 else None
            if tag==b'CELL':
                if flags & 0x20 or protected_cell(ed):protected.add(ident)
                else:protected.discard(ident)
            if ed in wanted or ed in ('VendorContainerChet','VendorContainerMoiraBrown'):
                (cells if tag==b'CELL' else vendors)[ed]=(canon(raw,masters),flags,fields_,masters)
    assert len(cells)==2 and len(vendors)==2
    for ed,(ident,flags,fs,ms) in vendors.items():
        linked=[]
        for k,v in fs:
            if k in (b'SCRI',b'SNAM',b'QNAM',b'CNTO'):v=remap(v,0,ms)
            if k==b'COED':
                # Inventory ownership entry for this stock has a null owner global/rank.
                if any(v[4:8]): raise ValueError(ed+' requires owner-specific COED decoding')
                v=remap(v,0,ms)
            if k==b'DATA':
                linked.append((b'CNTO',struct.pack('<Ii',len(ORDER)<<24|0x801,5)))
            linked.append((k,v))
        groups[b'CONT'].append(rec(b'CONT',ident,linked,flags))
    owner = len(ORDER) << 24
    for i, label in enumerate(('EmergencyBoxes','Toolboxes','ServiceCells','PatrolFactions','CarrierFactions','AdultHumanRaces'), 0x850):
        members = sorted(ref for ref, category in classifications.items() if category == i)
        assert members, label
        if i == 0x852:
            containers={key for key,value in classifications.items() if value in (0x850,0x851)}
            members=sorted(set(members) | placed_supply_cells(base,containers,protected))
            sites = out/'NVSE/Plugins/TTWVRFieldLights/supply-cells.txt'
            sites.parent.mkdir(parents=True,exist_ok=True)
            sites.write_text(''.join(f'{ORDER[ref>>24]}|{ref&0xffffff:06X}\n' for ref in members))
            continue
        groups[b'FLST'].append(rec(b'FLST',owner+i,[(b'EDID',string('FL'+label))]+[(b'LNAM',u32(ref)) for ref in members]))
    groups[b'GLOB'].append(rec(b'GLOB',owner+0x856,[(b'EDID',string('FLMetroTrial')),(b'FNAM',b's'),(b'FLTV',struct.pack('<f',0))]))
    core=header(ORDER,sum(len(v)+1 for v in groups.values()),0x858)
    (out/'TTWVRFieldLights.esp').write_bytes(core+b''.join(group(k,0,b''.join(v)) for k,v in groups.items()))
    blocks={}
    for ed,(ident,flags,fs,ms) in cells.items():
        d=dict(fs); local=ed=='SLGoodspringsCaveINT'
        inherit=struct.unpack('<I',d[b'LNAM'])[0]
        assert bool(inherit&1)!=local
        ambient=tuple(d[b'XCLL'][:3]) if local else (29,49,54)
        assert (local and ambient==(73,92,83)) or (not local and d[b'LTMP'][:3]==bytes.fromhex('315306'))
        edited=[]
        for k,v in fs:
            if k in (b'LTMP',b'XCIM',b'XEZN',b'XCAS',b'XCMO',b'XCWT'):v=remap(v,0,ms)
            if k==b'LNAM':v=u32(inherit&~1)
            if k==b'XCLL':v=bytes(round(x*.8) for x in ambient)+v[3:]
            edited.append((k,v))
        local_id=ident&0xffffff
        blocks.setdefault(local_id%10,{}).setdefault((local_id//10)%10,[]).append(rec(b'CELL',ident,edited,flags))
    data=b'';count=1
    for block,subs in sorted(blocks.items()):
        data+=group(u32(block),2,b''.join(group(u32(sub),3,b''.join(rows)) for sub,rows in sorted(subs.items())))
        count+=1+sum(1+len(rows) for rows in subs.values())
    (out/'TTWVRFieldLightsInteriors.esp').write_bytes(header(ORDER,count,0x800)+group(b'CELL',0,data))

if __name__=='__main__':
    import sys
    files(Path(sys.argv[1]),Path(sys.argv[2]))
