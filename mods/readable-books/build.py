import argparse
import hashlib
import json
import shutil
import subprocess
from pathlib import Path
from zipfile import ZIP_DEFLATED,ZIP_STORED,ZipFile
import assets
import records
from page_texture import pack_spread
from meshinfo import MeshArchive,inspect_model

ROOT=Path(__file__).resolve().parent
OUT=ROOT/"build"
BAKE=OUT/"r7-bake"
VERSION="1.1.9-r1"
STAGE=OUT/(VERSION+"-kit")
DATA=OUT/(VERSION+"-core")
RBR=Path("NVSE/user_defined_functions/RBR")
META=Path("NVSE/Plugins/TTWVRReadableBooks")

# FalloutNV.esm base IDs, including the BOOK forms restored by TTW.
# Each tuple lists the pristine copies using the same numbered stock cover.
PREWAR_COVERS = {
    1: (0x0C5D24,),
    2: (0x0FC9C0, 0x0199B3),
    3: (0x0FC9BA, 0x0199B4),
    4: (0x0943F2, 0x0FC9BB, 0x0199B5),
    5: (0x0FC9BC, 0x0199B9),
    6: (0x0FC9BD, 0x0199BA),
    7: (0x0FC9BE, 0x0199BB),
    8: (0x0FC9BF, 0x0199C2),
}
def pack_files(path,folder):
    with ZipFile(path,"w",ZIP_DEFLATED) as z:
        for f in sorted(folder.rglob("*")):
            if f.is_file():z.write(f,f.relative_to(folder))

def skill_scripts(books):
    code=["ref item","int slot","ref lesson","int av","int existing","float before","float gain","begin Function {item slot}",
          ' if eval item.AuxVarGetFlt "_RBRFinished"','  return',' endif']
    init=['ref cb','begin Function {}',' Call (CompileScript "RBR/Close.txt")',' let cb := CompileScript "RBR/Inventory.txt"']
    for n,b in enumerate(books):
        s=b["slot"];ed=b["editor"]
        code.extend([f' {"elseif" if n else "if"} eval slot == {s} && item.GetBaseObject == {ed}',f'  let av := {b["av"]}',f'  let lesson := RBRLesson{s}'])
        init.extend([f' AttachModel RBRRead{s} 1 "RBR\\Read{s}.nif"',f' SetEventHandlerAlt "ShowOff:OnPreActivateInventoryItem" cb 1::{ed}',f' SetEventHandlerAlt "ShowOff:OnPreActivateInventoryItem" cb 1::RBRRead{s}'])
    code+=[' else','  return',' endif',' let before := player.GetAVAlt av',
        ' let existing := player.GetItemCount lesson',' player.AddItem lesson 1 1',' if eval (player.GetItemCount lesson) != existing+1','  return',' endif',
        ' player.EquipItem lesson 0 1',' if eval (player.GetItemCount lesson) > existing','  player.RemoveItem lesson 1 1','  return',' endif',
        ' item.AuxVarSetFlt "_RBRFinished" 1',' let gain := (player.GetAVAlt av) - before',' if gain > 0','  PlaySound UIPopUpExperienceUp','  MessageEx "Skill increased by %.0f" gain',' endif',' SetFunctionValue 1','end']
    return "\n".join(code)+"\n","\n".join(init+['end'])+"\n"

def make(args):
    books=json.loads((BAKE/"catalog.json").read_text())
    skills=[b for b in books if b["source"]=="skills"]
    shapes=records.inventory_records(args.master,{b["form"] for b in skills}|{0x943f2})
    for patch in args.patches:shapes.update(records.inventory_records(patch,set(shapes)))
    decode=lambda f:f.rstrip(b"\0").decode("cp1252")
    for b in skills:
        f=shapes[b["form"]][1];b["av"]=32+f[b"DATA"][1];b["editor"]=decode(f[b"EDID"]);b["model"]=decode(f[b"MODL"])
    DATA.mkdir(parents=True,exist_ok=True); (STAGE/"Packs").mkdir(parents=True,exist_ok=True)
    shutil.copytree(ROOT/"NVSE",DATA/"NVSE",dirs_exist_ok=True)
    (DATA/RBR/"Init.txt").unlink(missing_ok=True)
    assets.materials(DATA)
    generic=decode(shapes[0x943f2][1][b"MODL"]).lower()
    bymesh={b["model"].lower():b["slot"] for b in skills}
    bymesh[generic]=3
    for b in books:
        m=b["model"].lower()
        if m not in bymesh:bymesh[m]=32+len(bymesh)
        b["art"]=bymesh[m]
    archive=MeshArchive(args.master.parent/"Fallout - Meshes.bsa")
    stock=[None]*max(bymesh.values());shape_names=set()
    for model,art in bymesh.items():
        key="meshes\\"+model
        if key in archive.entries:raw=archive.read(key)
        elif model==r"vegaslibraryproject\vaultdwellerbook.nif":
            raw=subprocess.check_output(["7z","x","-so",str(args.library),"meshes/VegasLibraryProject/vaultdwellerbook.nif"])
        else:raise ValueError(model)
        rows=inspect_model(raw)
        if not rows:raise ValueError("No covers in "+model)
        shape_names.update(r[0] for r in rows)
        name,(w,h,d),tex,crop=max(rows,key=lambda r:r[1][0]*r[1][1])
        entry=(w,h,max(d,.18),tex.removesuffix(".dds"),crop)
        if art in (1,2,3):entry=assets.STOCK[art-1]
        stock[art-1]=entry
    assets.STOCK=stock;assets.SKILL_ART={b["slot"] for b in skills}
    for art in bymesh.values():assets.book_model(DATA/"meshes/RBR",art,2)
    lines=['ref item','int conceal','int wasHidden','begin Function {item conceal}',
           ' if eval !conceal && !(player.AuxVarGetFlt "*_RBRHidden")','  return',' endif']
    for i,name in enumerate(sorted(shape_names)):
        lines+= [f' {"elseif" if i else "if"} eval ModelHasBlock item "{name}"',f'  let wasHidden := item.GetNifFlag "{name}" 0',f'  item.SetNifFlag "{name}" 0 conceal']
    lines+=[' endif',' if eval conceal && !wasHidden','  player.AuxVarSetFlt "*_RBRHidden" 1',' elseif conceal == 0','  player.AuxVarErase "*_RBRHidden"',' endif','end']
    (DATA/RBR/"Shell.txt").write_text("\n".join(lines)+"\n")
    finish,init=skill_scripts(skills)
    (DATA/RBR/"Finish.txt").write_text(finish)
    # Compile the form-to-cover mapping against the same art numbers as the packaged meshes.
    with (OUT/"PreWarForms.inc").open("w") as table:
        for cover, forms in PREWAR_COVERS.items():
            art = bymesh[rf"clutter\books\bookgeneric{cover:02d}.nif"]
            for form in forms:
                table.write(f"    {{0x{form:08x}, {art}}},\n")
    dll=DATA/"NVSE/Plugins/TTWVRReadableBooks.dll"
    subprocess.run(["i686-w64-mingw32-g++","-std=c++17","-O2","-Wall","-Wextra","-Werror","-static","-shared","-s","-I",str(OUT),str(ROOT/"src/WorldBooks.cpp"),"-o",str(dll)],check=True)
    docs=DATA/"docs/TTWVRReadableBooks";docs.mkdir(parents=True,exist_ok=True)
    for name in ("LICENSE","README.md"):shutil.copyfile(ROOT/name,docs/name)
    packs=STAGE/"Packs"
    pack_files(packs/"Core.zip",DATA)
    for enabled in (True,False):
        with ZipFile(packs/("WithSkills.zip" if enabled else "WithoutSkills.zip"),"w",ZIP_DEFLATED) as z:
            z.writestr("TTWVRReadableBooks.esp",records.build(skills,args.master,args.patches,enabled))
            z.writestr((RBR/"Init.txt").as_posix(),init if enabled else 'begin Function {}\n Call (CompileScript "RBR/Close.txt")\nend\n')
    stock_titles={"LIBVBSPediatricsBook":0x134996,"LIBVBSPsychologyBook":0x134995,"LIBVRRCMongolsBook":0x148c25}
    for key,label in (("skills","Skills"),("library","Library")):
        rows=[]
        with ZipFile(packs/(label+".zip"),"w",ZIP_DEFLATED,compresslevel=3) as z:
            for b in books:
                if b["source"]!=key:continue
                rows.append(f'{b["slot"]} {b["spreads"]} {b["art"]} {b["form"]:x} {b.get("copy",0):x} {stock_titles.get(b.get("record"),0):x}')
                with ZipFile(BAKE/f'{b["slot"]}.zip') as pages:
                    for name in pages.namelist():
                        z.writestr(name, pack_spread(pages.read(name)))
            z.writestr((META/(label+".tsv")).as_posix(),"\n".join(rows)+"\n")
    print("Baked packs",len(books),flush=True)
if __name__=="__main__":
    ap=argparse.ArgumentParser();ap.add_argument("master",type=Path);ap.add_argument("library",type=Path);ap.add_argument("patches",type=Path,nargs="*");make(ap.parse_args())
