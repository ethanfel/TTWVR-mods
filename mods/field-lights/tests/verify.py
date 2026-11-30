"""Read the shipped Fallout records and native meshes back from disk."""
import struct
import sys
import time
import wave
from collections import Counter
from pathlib import Path
if not hasattr(time,'clock'):time.clock=time.perf_counter
from pyffi.formats.nif import NifFormat as N

root=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(root/'tools'))
import records as esp
data=root/'build/Data'
core=data/'TTWVRFieldLights.esp'
optional=data/'TTWVRFieldLightsInteriors.esp'
records=list(esp.records(core,{b'MSTT',b'MISC',b'WEAP',b'STAT',b'LIGH',b'SOUN',b'RCPE',b'CONT'}))
counts=Counter(r[0] for r in records)
assert counts=={b'MSTT':2,b'MISC':5,b'WEAP':2,b'STAT':2,b'LIGH':5,b'SOUN':2,b'RCPE':1,b'CONT':2},counts
for tag,id,flags,subs,ms in records:
    entries=dict(subs)
    if tag==b'MSTT':
        assert (id&0xffffff) in (0x805,0x806) and b'ICON' not in entries
    if tag==b'WEAP':assert b'Holster' not in entries[b'FULL']
    if tag==b'LIGH' and (id&0xffffff)==0x807:
        assert struct.unpack_from('<I',entries[b'DATA'],12)[0]==0x23 and b'Flare.nif' in entries[b'MODL']
        assert entries[b'FULL']==b'R-3 Road Flare\0' and entries[b'SCRI']==esp.u32(0x12000857)
        script, = esp.records(core,{b'SCPT'})
        assert script[1]==0x12000857 and dict(script[3])[b'SCDA']==bytes.fromhex('1d00000010000800020004000000000011000000')
    elif tag==b'LIGH':
        assert len(entries[b'DATA'])==32 and struct.unpack_from('<I',entries[b'DATA'],4)[0]>=95
    if tag==b'CONT':
        supply=[struct.unpack('<Ii',v) for k,v in subs if k==b'CNTO' and v[3]==18]
        assert supply==[(0x12000801,5)]
    if tag==b'RCPE':assert id==0x12000832 and entries[b'RCOD']==esp.u32(0x12000801)
    if tag==b'SOUN':
        path=entries[b'FNAM'].rstrip(b'\0').decode().replace('\\','/')
        assert '//' not in path, path
        with wave.open(str(data/'sound'/path),'rb') as sound:
            assert sound.getnchannels()==1 and sound.getnframes()>5000
    if tag==b'LIGH' and (id&0xffffff)==0x821:
        assert struct.unpack('<I',entries[b'SNAM'])[0]==0x12000841
    if tag in {b'WEAP',b'STAT',b'MISC',b'MSTT'} and b'FieldLights' in entries[b'MODL']:
        assert (data/'meshes'/entries[b'MODL'][:-1].decode().replace('\\','/')).is_file()
categories = {i & 0xffffff: [int.from_bytes(v,'little') for k,v in fields if k == b'LNAM']
              for _,i,_,fields,_ in esp.records(core,{b'FLST'})}
assert set(categories) == {0x850,0x851,0x853,0x854,0x855}
assert all(ids and len(ids)==len(set(ids)) for ids in categories.values())
sites = (data/'NVSE/Plugins/TTWVRFieldLights/supply-cells.txt').read_text().splitlines()
assert 'Fallout3.esm|016DA7' in sites and 'FalloutNV.esm|1532F6' in sites
assert {'Fallout3.esm|017F40','Fallout3.esm|017F3E','Fallout3.esm|017F46'} <= set(sites)
assert 0x01eff7 in categories[0x851] and 0x037888 not in categories[0x851]  # factory / household metal boxes
assert len(sites)==len(set(sites))
assert 0x19 in categories[0x855] and not {0x42c2,0x3b3e}.intersection(categories[0x855])
assert not set(categories[0x850]).intersection(categories[0x851])
assert not set(categories[0x853]).intersection(categories[0x854])
trial, = esp.records(core,{b'GLOB'})
assert dict(trial[3])[b'EDID']==b'FLMetroTrial\0' and struct.unpack('<f',dict(trial[3])[b'FLTV'])[0] == 0
cells=list(esp.records(optional,{b'CELL'}))
assert {i for _,i,*_ in cells}=={0x06016da7,0x00153159}
for _,i,_,s,_ in cells:
    d=dict(s)
    assert tuple(d[b'XCLL'][:3])==((23,39,43) if i>>24 else (58,74,66))
    assert not int.from_bytes(d[b'LNAM'],'little')&1
for name in ['Torch','Flare','Burning','Spent']:
    nif=N.Data()
    with (data/'meshes/FieldLights'/(name+'.nif')).open('rb') as f:nif.read(f)
    node=nif.roots[0];assert node.name==b'FieldLight' and isinstance(node.collision_object.body.shape,N.bhkBoxShape)
    assert any(child.name==b'LampOrigin' and child.translation.y>5 for child in node.children)
    for sh in (b for b in nif.blocks if isinstance(b,N.BSShaderTextureSet)):
        for path in list(sh.textures)[:2]:
            tex=data/path.decode().replace('\\','/')
            raw=tex.read_bytes()
            assert raw[:4]==b'DDS ' and struct.unpack_from('<I',raw,28)[0]>=5
    if name in ('Flare','Spent'):
        assert all(b.name not in (b'FLFire',b'Fuse jet core') for b in nif.blocks if isinstance(b,N.NiAVObject))
    assert any(n.name==b'Ember' for n in node.children)==(name=='Burning')
for side in 'LR':
    for item in ('Flare','Torch'):
        nif=N.Data()
        with (data/'meshes/FieldLights'/f'Hand{side}{item}.nif').open('rb') as f:nif.read(f)
        root=nif.roots[0];body=root.children[0]
        assert not root.collision_object and not body.collision_object
        assert body.name==f'FLBody{side}{item}'.encode()
        nodes={n.name:n for n in body.children}
        assert nodes[b'LampOrigin'].translation.y>6
        if item=='Flare':
            assert b'FLFire' not in nodes and not nodes[b'FLCap'].flags&1
            assert not any(isinstance(b,N.NiTransformController) for b in nif.blocks)
        else:
            assert nodes[b'FLLens'].flags&1
            assert any(n.name==b'Beam air' for n in nodes[b'FLLens'].children)
    cap=N.Data()
    with (data/'meshes/FieldLights'/f'Hand{side}Cap.nif').open('rb') as f:cap.read(f)
    assert [n.name for n in cap.roots[0].children[0].children]==[b'FLCap']
fx=N.Data()
with (data/'meshes/FieldLights/FlareFire.nif').open('rb') as f:fx.read(f)
assert fx.roots[0].name==b'FLFuseEffect' and not fx.roots[0].collision_object
assert any(n.name==b'Fuse jet core' for n in fx.blocks if isinstance(n,N.NiTriShape))
assert sum(isinstance(b,N.NiTransformController) for b in fx.blocks)==9
for shader in (n for n in fx.blocks if isinstance(n,N.BSShaderNoLightingProperty)):
    assert (data/shader.file_name.decode().replace(chr(92),'/')).is_file()
print('Verified native meshes, collision, emitter markers, mipmapped textures, audio, item records, vendors and both optional cells.')
