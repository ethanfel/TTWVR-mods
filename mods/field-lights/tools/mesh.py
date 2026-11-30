"""Convert the approved props to native Fallout NIFs. Uses a local movable can as collision template."""
from pathlib import Path
import io, json, math, struct, sys, time
if not hasattr(time,'clock'): time.clock=time.perf_counter
from pyffi.formats.nif import NifFormat as N
from PIL import Image
import numpy as np
import effects

root=Path(__file__).resolve().parents[1]
stage=root/'build/Data'; art=root/'build/art'
textures=stage/'textures/FieldLights'; meshes=stage/'meshes/FieldLights'
for folder in [textures,meshes]: folder.mkdir(parents=True,exist_ok=True)

def dds(name,image):
    # Store the complete RGB mip chain. FNV can load the uncompressed DDS directly.
    image=image.convert('RGBA')
    top=io.BytesIO();image.save(top,format='DDS')
    raw=bytearray(top.getvalue()); levels=1
    while image.size!=(1,1):
        image=image.resize(tuple(max(1,d//2) for d in image.size),Image.Resampling.LANCZOS)
        temp=io.BytesIO();image.save(temp,format='DDS');raw.extend(temp.getvalue()[128:]);levels+=1
    struct.pack_into('<I',raw,8,struct.unpack_from('<I',raw,8)[0]|0x20000)
    struct.pack_into('<I',raw,28,levels);struct.pack_into('<I',raw,108,0x401008)
    (textures/(name+'.dds')).write_bytes(raw)
def srgb(x):
    return round(255*(12.92*x if x <= .0031308 else 1.055*x**(1/2.4)-.055))
def skin(form, parts, group):
    g=N.NiTriShape();g.name=group.encode();g.flags=14
    x=N.NiTriShapeData();g.data=x;verts=[];faces=[]
    for p in parts:
        off=len(verts);verts.extend(p['vertices']);faces.extend(tuple(off+i for i in f) for f in p['faces'])
    x.num_vertices=len(verts);x.has_vertices=x.has_normals=True;x.num_uv_sets=1
    for a in (x.vertices,x.normals,x.uv_sets):a.update_size()
    for i,(a,b,c,n,m,l,u,v) in enumerate(verts):
        x.vertices[i].x,x.vertices[i].y,x.vertices[i].z=a,b,c
        x.normals[i].x,x.normals[i].y,x.normals[i].z=n,m,l
        x.uv_sets[0][i].u,x.uv_sets[0][i].v=u,v
    x.set_triangles(faces);x.update_center_radius()
    sh=N.BSShaderPPLightingProperty();sh.shader_type=form.shader_type;sh.shader_flags.deepcopy(form.shader_flags);sh.shader_flags_2.deepcopy(form.shader_flags_2)
    sh.shader_flags.sf_skinned=0;sh.shader_flags.sf_environment_mapping=0;sh.shader_flags_2.sf_2_vertex_colors=0
    sh.texture_set=N.BSShaderTextureSet();sh.texture_set.num_textures=6;sh.texture_set.textures.update_size()
    mat=parts[0];name=('Torch' if mat['material']=='Chipped service enamel' else 'Flare') if mat['texture'] else ''.join(c for c in mat['material'] if c.isalnum())
    sh.texture_set.textures[0]=('textures\\FieldLights\\'+name+'.dds').encode()
    sh.texture_set.textures[1]=('textures\\FieldLights\\'+name+'_n.dds').encode()
    m=N.NiMaterialProperty();m.ambient_color.r=m.ambient_color.g=m.ambient_color.b=1
    m.diffuse_color.r=m.diffuse_color.g=m.diffuse_color.b=1;m.alpha=1;m.glossiness=30
    if group=='Ember':
        m.emissive_color.r,m.emissive_color.g,m.emissive_color.b=1,.20,.035
        sh.shader_flags.sf_own_emit=1
    g.add_property(m);g.add_property(sh);g.update_tangent_space();return g
effects.textures(dds)
source=Path(sys.argv[1])
for kind,variant in [('Torch','Torch'),('Flare','Flare'),('Flare','Burning'),('Flare','Spent')]:
    data=N.Data()
    with source.open('rb') as f:data.read(f)
    donor=data.roots[0];shader=next(x for x in data.blocks if isinstance(x,N.BSShaderPPLightingProperty))
    donor.set_children([]);donor.name=b'FieldLight';donor.controller=None
    cap_node=effects.group(N,'FLCap')
    groups={}
    for p in json.loads((art/(kind+'.json')).read_text()):
        cap=p['name'].startswith(('Removable striker cap','Cap grip','Striker pad'))
        if cap and variant in ('Burning','Spent'):continue
        key=p['material']
        if cap:key+=' cap'
        if key=='Lens':continue  # the opaque Gamebryo material would cover the reflector
        if variant=='Burning' and p['name']=='Ignition composition':
            key='Ember';p['material']=key;p['color']=[.97,.24,.034]
        groups.setdefault(key,[]).append(p)
    for group,parts in groups.items():
        first=parts[0]
        name=kind if first['texture'] else ''.join(c for c in first['material'] if c.isalnum())
        if not (textures/(name+'.dds')).exists():
            image=(Image.open(art/(kind+'.png')).resize((1024,512),Image.Resampling.LANCZOS)
                   if first['texture'] else Image.new('RGB',(16,16),tuple(srgb(v) for v in first['color'])))
            dds(name,image)
            grey=np.asarray(image.convert('L'),dtype=float)
            y,x=np.gradient(grey*.12);n=np.empty((*grey.shape,4),np.uint8)
            n[:,:,0]=np.clip(128-x,0,255);n[:,:,1]=np.clip(128+y,0,255);n[:,:,2]=255;n[:,:,3]=45 if kind=='Flare' else 110
            dds(name+'_n',Image.fromarray(n))
        shape=skin(shader,parts,group.removesuffix(' cap'))
        if group.endswith(' cap'):cap_node.add_child(shape)
        else:donor.add_child(shape)
    if cap_node.num_children:donor.add_child(cap_node)
    if variant=='Burning':
        donor.add_child(effects.flare(N))
    if variant=='Flare':
        # Capped and holstered meshes must contain no flame geometry, even for
        # RT scene collectors that enumerate individual shapes.
        fx=N.Data(version=data.version,user_version=data.user_version,user_version_2=data.user_version_2)
        fx.header.endian_type=1
        effect=effects.group(N,'FLFuseEffect')
        effect.add_child(effects.flare(N));fx.roots=[effect]
        with (meshes/'FlareFire.nif').open('wb') as f:fx.write(f)
    if variant=='Torch':
        bulb=next(part for values in groups.values() for part in values if part['name']=='Bulb')
        glow=effects.group(N,'FLLens',hidden=True)
        lit=skin(shader,[bulb],'LensOn');lit.scale=1.013
        mat=next(prop for prop in lit.properties if isinstance(prop,N.NiMaterialProperty))
        mat.emissive_color.r,mat.emissive_color.g,mat.emissive_color.b=1,.91,.70
        mat.emit_multi=4.5
        next(prop for prop in lit.properties if isinstance(prop,N.BSShaderPPLightingProperty)).shader_flags.sf_own_emit=1
        glow.add_child(lit);glow.add_child(effects.torch_air(N));donor.add_child(glow)
    marker=N.NiNode();marker.name=b'LampOrigin';marker.flags=14;marker.translation.y=6.7 if kind=='Torch' else 7.16;donor.add_child(marker)
    body=donor.collision_object.body;shape=N.bhkBoxShape();shape.radius=.025
    shape.material.material=5 if kind=='Torch' else 9
    shape.dimensions.x,shape.dimensions.y,shape.dimensions.z=(.24,.96,.24) if kind=='Torch' else (.125,1.12,.125)
    body.shape=shape;body.translation.x=body.translation.y=body.translation.z=0
    body.rotation.x=body.rotation.y=body.rotation.z=0;body.rotation.w=1
    body.update_mass_center_inertia(mass=.6 if kind=='Torch' else .23)
    with (meshes/(variant+'.nif')).open('wb') as f:data.write(f)
    if variant in ('Torch','Flare'):effects.hands(N,data,meshes,variant)
    print(variant, sum(len(p['faces']) for ps in groups.values() for p in ps),'triangles')
    if variant=='Flare':effects.hands(N,data,meshes,'Cap')
