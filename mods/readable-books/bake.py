"""Offline page baking. The player receives the finished mipmapped DDS files."""
import argparse
import functools
import hashlib
import json
import multiprocessing
import os
import struct
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
import numpy as np
from PIL import Image,ImageDraw,ImageFont
from sources import catalogue,extract

ROOT=Path(__file__).resolve().parent
OUT=ROOT/"build"/"r7-bake"
W,H=1536,768
FONTDIR=Path("/usr/share/fonts/TTF")
def font(file,size):
    return ImageFont.truetype(str(FONTDIR/(file+".ttf")),size,layout_engine=ImageFont.Layout.BASIC)
FACES={k:font(f,s) for k,f,s in (("body","DejaVuSerif",31),("head","DejaVuSerif-Bold",29),("title","DejaVuSansMono",22),("label","DejaVuSansMono",17))}
@functools.lru_cache(maxsize=24000)
def word_image(word,style):
    face=FACES[style]
    l,t,r,b=face.getbbox(word)
    img=Image.new("L",(max(1,r-l),max(1,b-t)),255)
    ImageDraw.Draw(img).text((-l,-t),word,font=face,fill=0)
    return img,l,t,round(face.getlength(word))

def paginate(paras):
    pages=[[]];y=0; line_height=37
    for para,style in paras:
        line=[];width=0
        rows=[]
        for raw in para.split():
            words=[raw]
            if len(raw)>26 and FACES[style].getlength(raw)>648:
                words=[];part=""
                for c in raw:
                    if part and FACES[style].getlength(part+c)>640:
                        words.append(part);part=""
                    part+=c
                if part:words.append(part)
            for word in words:
                advance=word_image(word,style)[3]
                if line and width+advance>648:
                    rows.append(line);line=[];width=0
                line.append((width,word));width+=advance+round(FACES[style].getlength(" "))
        if line:rows.append(line)
        if y and y+min(len(rows),2)*line_height+(line_height if style=="head" else 0)>538:
            pages.append([]);y=0
        for row in rows:
            if y+line_height>538:pages.append([]);y=0
            pages[-1].append((style,y,row));y+=line_height
        y+=10
    return pages

def sheet(book,pages,spread):
    image=Image.new("L",(W,H),255); draw=ImageDraw.Draw(image)
    for side in range(2):
        x=side*768+58; p=2*spread+side
        title=book["title"].upper()
        f=FACES["title"]
        while len(title)>1 and f.getlength(title)>648:title=title[:-2]+"…" if title.endswith("…") else title[:-1]+"…"
        draw.text((x,23),title,font=f,fill=72)
        draw.line((x,65,x+648,65),fill=130,width=2)
        credit="EXCERPT  /  JOKERINE" if book["source"]=="skills" else "NEW VEGAS LIBRARY PROJECT"
        if book["source"]=="skills" and p>=book["notes_at"]:credit="FIELD NOTE  /  TTWVR READABLE BOOKS"
        draw.text((x,83),credit,font=FACES["label"],fill=90)
        if p<len(pages):
            for style,y,words in pages[p]:
                for offset,word in words:
                    glyph,l,t,_=word_image(word,style)
                    image.paste(glyph,(x+offset+l,130+y+t))
        elif p==len(pages):draw.text((x,140),"End of reading",font=FACES["body"],fill=80)
        draw.line((x,695,x+648,695),fill=130,width=2)
        nav=("‹  CLOSE" if spread==0 else "‹  BACK") if side==0 else ("CLOSE  ›" if (spread+1)*2>=len(pages) else "TURN  ›")
        draw.text((x if side==0 else x+648,713),nav,font=FACES["label"],fill=60,anchor="lt" if not side else "rt")
        draw.text((x+648 if not side else x,713),str(p+1),font=FACES["label"],fill=60,anchor="rt" if not side else "lt")
    return image

# Uniform endpoints preserve the warm paper/ink palette. Repetitive blank blocks compress well in ZIP.
def color(r,g,b):return (r>>3)<<11|(g>>2)<<5|(b>>3)
ENDPOINTS=color(203,183,150)|(color(42,36,29)<<16)
LUT=np.array([1 if n<43 else 3 if n<128 else 2 if n<213 else 0 for n in range(256)],dtype=np.uint8)
def dds(im):
    w,h=im.size; levels=[]
    while True:
        arr=LUT[np.asarray(im)]
        extra=(-arr.shape[0]%4,-arr.shape[1]%4)
        if any(extra):arr=np.pad(arr,((0,extra[0]),(0,extra[1])),mode="edge")
        groups=arr[:,0::4]|arr[:,1::4]<<2|arr[:,2::4]<<4|arr[:,3::4]<<6
        rows=groups.reshape(groups.shape[0]//4,4,-1).transpose(0,2,1)
        data=np.empty((*rows.shape[:2],8),dtype=np.uint8)
        data[:,:,:4]=np.frombuffer(struct.pack("<I",ENDPOINTS),np.uint8);data[:,:,4:]=rows
        levels.append(data.tobytes())
        if im.size==(1,1):break
        im=im.resize(tuple(max(1,n//2) for n in im.size),Image.Resampling.BOX)
    header=struct.pack("<7I",124,0xA1007,h,w,len(levels[0]),0,len(levels))+bytes(44)+struct.pack("<II4s5I",32,4,b"DXT1",0,0,0,0,0)+struct.pack("<5I",0x401008,0,0,0,0)
    return b"DDS "+header+b"".join(levels)

def bake(book):
    out=OUT/f'{book["slot"]}.zip'
    paragraphs=[(p.lstrip("- ") if book["source"]=="skills" else p,"head" if book["source"]=="skills" and p.startswith("-") else "body") for p in book["paragraphs"]]
    pages=paginate(paragraphs)
    if book["source"]=="skills":
        book["notes_at"]=len(pages)
        pages.extend(paginate([("Wasteland field note","head"),(book["note"],"body")]))
    count=(len(pages)+1)//2
    tmp=out.with_suffix(".tmp")
    with ZipFile(tmp,"w",ZIP_DEFLATED,compresslevel=5) as pack:
        for i in range(count):
            pack.writestr(f'textures/RBR/Print/{book["slot"]}_{i+1}.dds',dds(sheet(book,pages,i)))
    os.replace(tmp,out)
    return {k:v for k,v in book.items() if k not in ("paragraphs","note","notes_at")}|{"spreads":count}

def main():
    ap=argparse.ArgumentParser()
    ap.add_argument("skills",type=Path);ap.add_argument("library",type=Path)
    ap.add_argument("--jobs",type=int,default=10)
    args=ap.parse_args();OUT.mkdir(parents=True,exist_ok=True)
    books=catalogue(extract(args.skills,"skills"),extract(args.library,"library"))
    items=[]
    with multiprocessing.Pool(args.jobs) as pool:
        for book in pool.imap_unordered(bake,books,chunksize=1):
            items.append(book)
            if len(items)%20==0:print(f"Baked {len(items)} / {len(books)}",flush=True)
    (OUT/"catalog.json").write_text(json.dumps(sorted(items,key=lambda b:b["slot"]),indent=2))
    (OUT/"sources.json").write_text(json.dumps({key:hashlib.file_digest(path.open("rb"),"sha256").hexdigest() for key,path in [("skills",args.skills),("library",args.library)]}))
    print("Finished",len(items),"books",sum(b["spreads"] for b in items),"spreads",flush=True)
if __name__=="__main__":main()
