"""Generate an open hardback and legible, mipmapped paper for each spread."""
import io
import math
import struct
import numpy as np
import time
from pathlib import Path
from page_texture import PRINT_U, PRINT_V
from PIL import Image, ImageDraw, ImageFont

if not hasattr(time, "clock"):
    time.clock = time.perf_counter
from pyffi.formats.nif import NifFormat as N

FONT = Path("/usr/share/fonts/TTF")
def font(name, size):
    return ImageFont.truetype(str(FONT / (name + ".ttf")), size)

def dds(path, image, compress=False):
    data = bytearray()
    levels = 0
    while True:
        buf = io.BytesIO()
        image.convert("RGB" if compress else "RGBA").save(buf,format="DDS",**({"pixel_format":"DXT1"} if compress else {}))
        data.extend(buf.getvalue()[128 if levels else 0:])
        levels += 1
        if image.size == (1,1):
            break
        image = image.resize(tuple(max(1,v//2) for v in image.size),Image.Resampling.LANCZOS)
    struct.pack_into("<I",data,8,struct.unpack_from("<I",data,8)[0] | 0x20000)
    struct.pack_into("<I",data,28,levels)
    struct.pack_into("<I",data,108,0x401008)
    path.write_bytes(data)

def node(name, xyz=(0,0,0)):
    x=N.NiNode();x.flags=14;x.name=name.encode()
    x.translation.x,x.translation.y,x.translation.z=xyz
    return x

def surface(name, tex, quads, normal=None, vertex_normal=None):
    shape=N.NiTriShape();shape.flags=14;shape.name=name.encode()
    data=N.NiTriShapeData();shape.data=data
    data.num_vertices=4*len(quads);data.has_vertices=True;data.has_normals=True;data.num_uv_sets=1
    for arr in (data.vertices,data.normals,data.uv_sets):arr.update_size()
    faces=[]
    for i,(vertices,uv) in enumerate(quads):
        a,b,c=vertices[:3]
        p=[b[j]-a[j] for j in range(3)];q=[c[j]-a[j] for j in range(3)]
        n=[p[1]*q[2]-p[2]*q[1],p[2]*q[0]-p[0]*q[2],p[0]*q[1]-p[1]*q[0]]
        length=math.sqrt(sum(v*v for v in n))
        for j,((x,y,z),(u,v)) in enumerate(zip(vertices,uv)):
            k=4*i+j
            data.vertices[k].x,data.vertices[k].y,data.vertices[k].z=x,y,z
            data.normals[k].x,data.normals[k].y,data.normals[k].z=(vertex_normal(x,y,z) if vertex_normal else [a/length for a in n])
            data.uv_sets[0][k].u,data.uv_sets[0][k].v=u,v
        k=4*i;faces.extend(((k,k+1,k+2),(k,k+2,k+3)))
    data.set_triangles(faces);data.update_center_radius()
    material=N.NiMaterialProperty();material.alpha=1
    for c in (material.diffuse_color,material.ambient_color):
        c.r=c.g=c.b=1
    material.glossiness=3
    shader=N.BSShaderPPLightingProperty();shader.shader_type=1
    shader.shader_flags.sf_z_buffer_test=1
    shader.shader_flags_2.sf_2_z_buffer_write=1
    shader.shader_flags.sf_remappable_textures=1
    # Opaque paper catches the game's scene lighting.
    textures=N.BSShaderTextureSet();shader.texture_set=textures
    textures.num_textures=6;textures.textures.update_size()
    textures.textures[0]=(tex if tex.endswith(".dds") else "textures\\RBR\\"+tex+".dds").encode()
    textures.textures[1]=(normal or "textures\\RBR\\paper_n.dds").encode()
    shape.add_property(material);shape.add_property(shader);shape.update_tangent_space()
    return shape


UV=((0,1),(1,1),(1,0),(0,0))
# UV ranges on the installed book cover atlases. Reference the game's textures.
STOCK=(
    (9.4,13.3,3.03,r"textures\clutter\junk\BookScience01",(.24,.98,.00,.83)),
    (7.2,10.0,.55,r"textures\clutter\junk\BookElectronics",(.24,.99,.01,.83)),
    (6.6,10.0,1.45,r"textures\clutter\BookGeneric01",(.68,.986,.511,.986)),
    (6.6,10.0,1.45,r"textures\clutter\BookGeneric01",(.68,.986,.011,.486)),
)

def panel(x0,x1,h,z0,z1,uv=UV):
    return ([(x0,-h,z0),(x1,-h,z1),(x1,h,z1),(x0,h,z0)],uv)

def reversed_face(quad):
    points,uv=quad
    return (points[::-1],uv[::-1])

def leaf_height(t,w):
    # Curved paper rises out of the gutter and arches toward the fore-edge.
    return .16 + w*(.085*math.sin(math.pi*t)+.026*t)

def page_face(slot,spread,side,w,h,flipping=False,back=False):
    quads=[]
    reach=w*1.92
    for band in range(10):
        t0,t1=band/10,(band+1)/10
        x0,x1=(reach*t0,reach*t1) if side>0 else (-reach*t1,-reach*t0)
        def vertex(x,y):
            t=abs(x)/reach
            # Give the turning leaf a curl at the free edge.
            lift=w*.11*t*t*((y/h+1)/2) if flipping else 0
            z=leaf_height(t,w)+lift+(.12 if flipping else 0)-(.028 if back else 0)
            return (x,y,z)
        def tex_u(x):
            return PRINT_U * (.5 + (-x if back else x)/(2*reach))
        pts=[vertex(x0,-h),vertex(x1,-h),vertex(x1,h),vertex(x0,h)]
        uv=[(tex_u(x0),PRINT_V),(tex_u(x1),PRINT_V),(tex_u(x1),0),(tex_u(x0),0)]
        quads.append(reversed_face((pts,uv)) if back else (pts,uv))
    def paper_normal(x,y,z):
        t=abs(x)/reach
        slope=w*(.085*math.pi*math.cos(math.pi*t)+.026)
        cross_slope=0
        if flipping:
            slope+=w*.11*t*(y/h+1)
            cross_slope=w*.11*t*t/(2*h)
        normal=np.array([-side*slope/reach,-cross_slope,1.0])
        return normal*((-1 if back else 1)/np.linalg.norm(normal))
    return surface(f"RBRInk{side}_{spread}_{int(flipping)}","paper",quads,
                   vertex_normal=paper_normal)

def bound_half(parent,side,slot,spread_count):
    w,h,depth,atlas,crop=STOCK[slot-1]
    reach=1.92*w
    top=leaf_height(1,w)
    bottom=-max(.42,depth)
    board_thickness=max(.13,min(.35,depth*.20))
    # Each leaf block has a fore-edge, head and tail with fine visible strata.
    edge_quads=[]
    for t0,t1 in zip(np.linspace(0,1,11)[:-1],np.linspace(0,1,11)[1:]):
        x0,x1=sorted((side*reach*t0,side*reach*t1))
        z0,z1=(leaf_height(abs(x)/reach,w) for x in (x0,x1))
        for y in (-h,h):
            points=[(x0,y,bottom+board_thickness),(x1,y,bottom+board_thickness),(x1,y,z1),(x0,y,z0)]
            edge_quads.append((points if y<0 else points[::-1],UV))
    fore=[(side*reach,-h,bottom+board_thickness),(side*reach,h,bottom+board_thickness),(side*reach,h,top),(side*reach,-h,top)]
    edge_quads.append((fore if side>0 else fore[::-1],UV))
    parent.add_child(surface("RBRLeaves"+str(side),"edges",edge_quads))
    x0,x1=sorted((0,side*(reach+.35)))
    outside=panel(x0,x1,h+.32,bottom,bottom)
    u0,u1,v0,v1=crop
    u=(u1,u0) if side<0 else (u0,u1)
    uv=[(u[0],v1),(u[1],v1),(u[1],v0),(u[0],v0)]
    parent.add_child(surface("RBRJacket"+str(side),atlas+".dds",
                             [reversed_face((outside[0],uv))],atlas+"_n.dds"))
    corners=outside[0]
    board=[panel(x0,x1,h+.32,bottom+board_thickness,bottom+board_thickness)]
    for a,b in zip(corners,corners[1:]+corners[:1]):
        board.append(([a,b,(b[0],b[1],bottom+board_thickness),(a[0],a[1],bottom+board_thickness)],UV))
    parent.add_child(surface("RBRBoard"+str(side),"cloth",board))
    label="Left" if side<0 else "Right"
    for spread in (1,):
        sheet=node(f"RBR{label}{spread}")
        sheet.add_child(page_face(slot,spread,side,w,h))
        sheet.flags|=int(spread!=1)
        parent.add_child(sheet)

def tab(name,x,y,z,w,h):
    tabnode=node(name,(x,y,z))
    points=[(-w,-h,0),(w,-h,0),(w,h,0),(-w,h,0)]
    tabnode.add_child(surface(name+"Print","read",[(points,UV), (points[::-1],UV)]))
    return tabnode

def write_nif(path,root):
    data=N.Data(version=0x14020007,user_version=11,user_version_2=34)
    data.header.endian_type=1;data.roots=[root]
    with path.open("wb") as dest:data.write(dest)

SKILL_ART={1,2}

def book_model(meshes,slot,spread_count):
    w,h,depth,_,_=STOCK[slot-1]
    root=node("RBRWorldBook")
    root.add_child(node("RBRSpreadCount",(spread_count,0,0)))
    root.add_child(node("RBRCoverTap",(w*.65,0,depth+.3)))
    binding=node("RBRBinding",(-w,0,0))
    binding.flags|=1
    root.add_child(binding)
    hinge=node("RBRLeftHinge")
    binding.add_child(hinge)
    bound_half(hinge,-1,slot,spread_count)
    bound_half(binding,1,slot,spread_count)
    # A rounded cloth joint fills the space between the boards as the hinge moves.
    # Keep its top below the paper in the gutter.
    spine=[]
    radius=max(.28,depth*.50)
    cy=-radius+.03
    points=[(radius*math.cos(theta),cy+radius*math.sin(theta))
            for theta in np.linspace(0,2*math.pi,17)]
    for (x0,z0),(x1,z1) in zip(points,points[1:]):
        spine.append(([(x0,-h,z0),(x0,h,z0),(x1,h,z1),(x1,-h,z1)],UV))
        for y in (-h,h):
            # The central point lies on the diameter of a narrow, convex strip.
            if max(z0,z1)>cy and min(z0,z1)>=cy-1e-6:
                cap=[(x0,y,2*cy-z0),(x1,y,2*cy-z1),(x1,y,z1),(x0,y,z0)]
                if abs(x0-x1)>.0001 and abs(z1-z0)>.0001:
                    # Avoid degenerate triangles at either end of the diameter.
                    eps=.0001
                    cap[0]=(x0,y,min(cap[0][2],z0-eps))
                    cap[1]=(x1,y,min(cap[1][2],z1-eps))
                    spine.append((cap if y>0 else cap[::-1],UV))
    binding.add_child(surface("RBRSpine","cloth",spine))
    hinge.add_child(node("RBRPrevious",(-1.67*w,-.72*h,leaf_height(.87,w))))
    binding.add_child(node("RBRNext",(1.67*w,-.72*h,leaf_height(.87,w))))
    leaf=node("RBRTurningLeaf")
    leaf.flags|=1
    for spread in range(1,spread_count):
        faces=node(f"RBRLeaf{spread}")
        faces.flags&=~1
        faces.add_child(page_face(slot,spread,1,w,h,True))
        faces.add_child(page_face(slot,spread+1,1,w,h,True,True))
        leaf.add_child(faces)
    binding.add_child(leaf)
    if slot in SKILL_ART:
        opened=tab("RBROpenRead",1.54*w,.88*h,leaf_height(.8,w)+.2,w*.38,h*.11)
        opened.flags|=1
        binding.add_child(opened)
        slip=node("RBRReadSlip")
        slip.add_child(tab("RBRReadTop",.52*w,.70*h,depth+.20,w*.44,h*.14))
        underside=tab("RBRReadBottom",.52*w,.70*h,-depth-.20,w*.44,h*.14)
        slip.add_child(underside)
        write_nif(meshes/f"Read{slot}.nif",slip)
    write_nif(meshes/f"World{slot}.nif",root)

def materials(root):
    meshes=root/"meshes/RBR";textures=root/"textures/RBR"
    for folder in meshes,textures:folder.mkdir(parents=True,exist_ok=True)
    edges=Image.new("RGB",(64,128),"#c5ad80")
    draw=ImageDraw.Draw(edges)
    for y in range(0,128,5):
        draw.line((0,y,63,y),fill=("#997e59" if y%10 else "#ad9672"))
    dds(textures/"edges.dds",edges)
    for name,rgb in (("cloth",(75,55,38)),("paper_n",(128,128,255,8))):
        dds(textures/(name+".dds"),Image.new("RGBA",(8,8),rgb))
    stamp=Image.new("RGB",(512,208),"#e2c99a")
    ink=ImageDraw.Draw(stamp)
    ink.rectangle((9,9,502,198),outline="#374831",width=9)
    ink.text((256,95),"READ",font=font("DejaVuSans-Bold",134),anchor="mm",fill="#293d2a")
    dds(textures/"read.dds",stamp)
    dds(textures/"paper.dds",Image.new("RGBA",(8,8),(203,183,150,255)))
