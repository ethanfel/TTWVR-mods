"""Original looping road-flare effects and rigid hand attachments for FNV."""
from math import cos, sin, pi
from pathlib import Path

import numpy as np
from PIL import Image

def group(N, name, hidden=False):
    node=N.NiNode()
    node.name=name.encode()
    node.flags=15 if hidden else 14
    return node

def material_texture(N, name, texture):
    shader=N.BSShaderNoLightingProperty()
    shader.shader_type=33
    shader.shader_flags.sf_decal_single_pass=0
    shader.shader_flags.sf_alpha_texture=1
    shader.falloff_stop_opacity=1
    shader.file_name=('textures\\FieldLights\\'+texture+'.dds').encode()
    shader.shader_flags.sf_z_buffer_test=1
    shader.shader_flags_2.sf_2_z_buffer_write=0
    return shader

def card(N, texture, width, height, angle):
    g=N.NiTriShape();g.name=texture.encode();g.flags=14
    d=N.NiTriShapeData();g.data=d
    d.num_vertices=4;d.has_vertices=True;d.num_uv_sets=1
    d.vertices.update_size();d.uv_sets.update_size()
    for j,(side,y,u,v) in enumerate([(-1,0,0,1),(1,0,1,1),(1,height,1,0),(-1,height,0,0)]):
        a=d.vertices[j];a.x=side*width*cos(angle);a.y=y;a.z=side*width*sin(angle)
        d.uv_sets[0][j].u=u;d.uv_sets[0][j].v=v
    d.set_triangles([(0,1,2),(0,2,3),(2,1,0),(3,2,0)]);d.update_center_radius()
    alpha=N.NiAlphaProperty()
    # SRC_ALPHA + ONE for fire, SRC_ALPHA + INV_SRC_ALPHA for soot.
    alpha.flags=1|(6<<1)|((7 if texture=='FlareSmoke' else 0)<<5)
    g.add_property(alpha);g.add_property(material_texture(N,g.name,texture))
    return g

def animation(N,node,duration,positions=None,scales=None,phase=0.):
    c=N.NiTransformController();c.target=node;c.flags=8;c.frequency=1;c.phase=phase
    c.start_time=0;c.stop_time=duration
    i=N.NiTransformInterpolator();c.interpolator=i;data=N.NiTransformData();i.data=data
    for group_,keys in [(data.translations,positions),(data.scales,scales)]:
        if not keys:continue
        group_.interpolation=1;group_.num_keys=len(keys);group_.keys.update_size()
        for key,(t,val) in zip(group_.keys,keys):
            key.time=t*duration
            if isinstance(val,tuple):key.value.x,key.value.y,key.value.z=val
            else:key.value=val
    node.controller=c

def textures(dds):
    y,x=np.mgrid[0:128,0:64];along=1-y/127;side=x/31.5-1
    center=.10*np.sin(along*13)*along
    width=.08+.64*(1-along)**.72
    hot=np.exp(-((side-center)/width)**2*4)
    coverage=(np.maximum(0,1-np.abs((side-center)/width)**1.55)**1.3
              *np.minimum(along*24,1)*(1-along)**.55)
    def write(name,r,g,b,a):
        cols=np.broadcast_arrays(r,g,b,a)
        dds(name,Image.fromarray(np.clip(np.stack(cols,axis=-1)*255,0,255).astype('uint8'),'RGBA'))
    write('FlareJet',1,.14+.85*hot*(1-along*.6),.025+.86*hot**3*(1-along)**2,coverage)
    blob=np.exp(-6*(side**2+(along*2-1)**2))
    write('FlareSpark',1,.69,.20,blob)
    radial=side**2+(along*2-1)**2
    write('FlareGlare',1,.31+.67*np.exp(-20*radial),.08+.88*np.exp(-33*radial),
          np.maximum(0,np.exp(-5*radial)-np.exp(-5))*.68)
    write('TorchAir',1,.96,.85,(1-along)**2.5*np.exp(-4.5*side**2)*.037)
    turb=.08*np.sin(17*along+3*side)+.06*np.cos(14*side-6*along)
    write('FlareSmoke',.39,.35,.31,np.clip(blob*(.21+turb),0,.33))

def flare(N):
    fx=group(N,'FLFire');fx.translation.y=6.86
    jet=group(N,'Flame');fx.add_child(jet)
    for j in range(3):
        jet.add_child(card(N,'FlareJet',1.8,8.1,j*pi/3))
    # A solid incandescent jet remains aligned with the tube when it lands.
    core=N.NiTriShape();core.name=b'Fuse jet core';core.flags=14
    data=N.NiTriShapeData();core.data=data
    rings=[(0,.50),(.7,.63),(2.2,.42),(4.2,.18),(5.3,.025)]
    segments=12
    data.num_vertices=len(rings)*segments;data.has_vertices=True;data.num_uv_sets=1
    data.vertices.update_size();data.uv_sets.update_size()
    faces=[]
    for row,(y,radius) in enumerate(rings):
        for j in range(segments):
            idx=row*segments+j;angle=2*pi*j/segments
            v=data.vertices[idx];v.x=radius*cos(angle);v.y=y;v.z=radius*sin(angle)
            uv=data.uv_sets[0][idx];uv.u=.5;uv.v=.49+.40*y/rings[-1][0]
            if row:
                nxt=row*segments+(j+1)%segments
                faces.extend([(idx-segments,idx,nxt),(idx-segments,nxt,nxt-segments)])
    data.set_triangles(faces);data.update_center_radius()
    core.add_property(material_texture(N,'Fuse jet core','FlareGlare'))
    jet.add_child(core)
    halo=N.NiBillboardNode();halo.name=b'Fuse glare';halo.flags=14
    halo.translation.y=.85
    face=card(N,'FlareGlare',1.8,3.6,0);face.translation.y=-1.8
    halo.add_child(face);fx.add_child(halo)
    animation(N,jet,.33,scales=[(0,1),(.20,.85),(.39,1.1),(.57,.91),(.81,1.06),(1,1)])
    for j in range(6):
        a=j*2.39996;dx=2*cos(a);dz=2*sin(a);life=.42+j*.058
        spark=group(N,'Spark'+str(j));fx.add_child(spark)
        for angle in (0,pi/2):spark.add_child(card(N,'FlareSpark',.20,.75,angle))
        animation(N,spark,life,[(0,(0,1.,0)),(.54,(dx,3.4+j*.23,dz)),(1,(2.4*dx,5+j*.39,2.4*dz))],
                  [(0,.02),(.12,1),(.75,.82),(1,.01)],life*j/6)
    for j in range(2):
        smoke=group(N,'Smoke'+str(j));fx.add_child(smoke)
        for a in (0,pi/2):smoke.add_child(card(N,'FlareSmoke',2.1,4.3,a+j*.4))
        animation(N,smoke,1.55,[(0,(0,1.1,0)),(.55,(.4,4.6,.25)),(1,(1.3,7.8,.7))],
                  [(0,.03),(.28,.8),(.63,1.15),(1,.02)],j*.775)
    return fx

def torch_air(N):
    # Tapered, depth-tested air scattering. Broad edges and the far end go
    # transparent. Opaque scene geometry occludes it independently in each eye.
    root=group(N,'Beam air')
    root.translation.y=6.7
    for j in range(4):
        angle=j*pi/4
        sheet=card(N,'TorchAir',1.,1.,angle)
        data=sheet.data
        for i,vertex in enumerate(data.vertices):
            depth=155. if i>=2 else 0.
            width=(1.1+.16*depth)*(-1 if i in (0,3) else 1)
            vertex.x=width*cos(angle);vertex.y=depth;vertex.z=width*sin(angle)
        data.update_center_radius()
        root.add_child(sheet)
    return root

def hands(N,data,meshes,variant):
    # Calibrated cylinder grip in the animated Bip01 Hand frame. Model +Y runs
    # to the business end. The thumb slider sits on the negative model-Z side.
    for h,side in enumerate(('L','R')):
        n=N.NiNode();n.name=('FLHeld'+side+variant).encode();n.flags=14
        obj=data.roots[0]
        part=group(N,'FLBody'+side+variant)
        a=.31225 if h else -.31225
        # Rows here use the NIF file convention (basis vectors in rows).
        for row,values in enumerate(((0,-1,0),(.95,0,a),(-a,0,.95)),1):
            for col,val in enumerate(values,1):setattr(part.rotation,f'm_{row}{col}',val)
        part.translation.x=8.515;part.translation.y=2.84
        part.translation.z=1.433 if h else -1.433
        if variant=='Flare':
            # +Y goes towards the thumb. The tube crosses all four fingers.
            sign=1 if h else -1
            for row,values in enumerate(((1,0,0),(0,0,sign),(0,-sign,0)),1):
                for col,val in enumerate(values,1):setattr(part.rotation,f'm_{row}{col}',val)
            part.translation.x=6.35;part.translation.y=2.35;part.translation.z=0
        if variant=='Cap':
            # Centre the removed cap in the curled fingers instead of offsetting it
            # by the full length of the flare.
            cap=next(n for n in obj.children if n.name==b'FLCap')
            part.add_child(cap)
            part.translation.x-=.95*7.0
            part.translation.z-=a*7.0
        else:
            for child in obj.children:part.add_child(child)
        n.add_child(part)
        held=N.Data(version=data.version,user_version=data.user_version,user_version_2=data.user_version_2)
        held.header.endian_type=1;held.roots=[n]
        with (meshes/('Hand'+side+variant+'.nif')).open('wb') as f:held.write(f)
