# SPDX-License-Identifier: GPL-3.0-only
"""Read only the source plugin from each author's archive at release-build time."""
import html
import re
import struct
import subprocess
import zlib
from html.parser import HTMLParser

# Slot 1 and 2 retain their test-save form IDs. Slots 3–6 were used in r6.
# Source editor ID, Fallout form, actor value, and an original, separately credited field note.
SKILLS = {
    "aaaBooksBigBookScience": (1,0x3403C,"Science","The vault classroom keeps a control sample on the shelf. When its label faded, three students confidently reported three different results. The teacher now grades the notebook before the answer."),
    "aaaBooksDeansElectronics": (2,0x3403D,"Repair","At the Megaton repair counter, a radio that only worked on Sundays sat untouched for a month. The fault turned out to be the owner. Sunday was the one day he brought charged cells."),
    "aaaBooksTalesJerky": (7,0x34042,"Barter","The Junktown trader marked each bag with both its weight and its price. By dusk the dealer across the lane had copied the prices. He had forgotten to copy the weights."),
    "aaaBooksNikolaTesla": (8,0x34041,"EnergyWeapons","The Brotherhood inventory clerk found two different charge readings on the same training cell. One came from a bench report. The other was the number a scribe had penciled on it six winters ago."),
    "aaaBooksDuckNCover": (9,0x6A80C,"Explosives","In the school photograph every child is under a desk except the class monitor. She is still at the blackboard, marking herself absent from the drill."),
    "aaaBooksGunsNBullets": (10,0x3403E,"Guns","The NCR quartermaster could account for every crate on the manifest. It took the brahmin driver to point out that the manifest belonged to the caravan behind them."),
    "aaaBooksTumblersToday": (11,0x34046,"Lockpick","The motel clerk swore all twelve room keys were different. The locksmith agreed. The little aluminum tags did indeed carry twelve different numbers."),
    "aaaBooksDCJournalMedicine": (12,0x34043,"Medicine","The Followers' clinic keeps two columns in its intake book. One records what the traveler noticed. The other records what the examiner saw. It is surprising how often the first column holds the date everyone needs."),
    "aaaBooksGrognak": (13,0x34040,"MeleeWeapons","On the final panel Grognak hoists his prize before a cheering crowd. In the margins a young reader has drawn the next panel: the long walk home carrying it."),
    "aaaBooksChineseArmy": (14,0x34045,"Sneak","An old training photograph shows a sentry studying an empty road. The handwritten caption asks the reader to count the shadows. Someone has circled the photographer's own."),
    "aaaBooksLying": (15,0x34044,"Speech","The mayor promised every resident a seat at the meeting. On election night the hall contained eighty folding chairs and a very long queue of residents who wished he had promised a larger hall."),
    "aaaBooksWastelandGuide": (16,0x160227,"Survival","A caravan map marked a pump with a blue cross. The next traveler added a date. The third added a line of thanks. Only the date told the fourth traveler how long it had been since anyone drew water."),
    "aaaBooksPugilism": (17,0x3403F,"Unarmed","The old boxing gym has a board for wins and losses. Underneath, in smaller chalk, the custodian has kept the only undefeated record in the building: evenings he locked up on time."),
}

class BookHTML(HTMLParser):
    def __init__(self):
        super().__init__(convert_charrefs=True)
        self.parts=[]
    def handle_starttag(self,tag,attrs):
        if tag in ("br","div","hr","p"): self.parts.append("\n")
    def handle_endtag(self,tag):
        if tag in ("p","div"): self.parts.append("\n")
    def handle_data(self,data):
        self.parts.append(data)
    def paragraphs(self):
        return [line for raw in "".join(self.parts).splitlines() if (line:=" ".join(raw.split()))]

def extract(path,source):
    plugin="ReadBookExcerptsNV.esp" if source=="skills" else "NewVegasLibraryProject.esm"
    if path.name.lower()==plugin.lower():
        return path.read_bytes()
    cmd=["unrar","p","-inul",str(path),plugin] if path.suffix.lower()==".rar" else ["7z","x","-so",str(path),plugin]
    return subprocess.check_output(cmd)

def unpack(data):
    if data[:4]!=b"TES4": raise ValueError("Expected a Fallout plugin")
    pos=0
    while pos<len(data):
        kind,size,flags,form=struct.unpack_from("<4sIII",data,pos)
        pos+=24
        if kind==b"GRUP": continue
        if size>len(data)-pos: raise ValueError("Truncated record")
        buf=data[pos:pos+size]; pos+=size
        if kind not in (b"NOTE",b"BOOK",b"MISC"):continue
        if flags&0x40000:buf=zlib.decompress(buf[4:])
        fields={}; i=0; extended=None
        while i<len(buf):
            tag,n=struct.unpack_from("<4sH",buf,i); i+=6
            if tag==b"XXXX":
                if n!=4 or i+4>len(buf):raise ValueError("Invalid extended subrecord")
                extended=struct.unpack_from("<I",buf,i)[0];i+=4;continue
            if extended is not None:n,extended=extended,None
            if i+n>len(buf):raise ValueError("Truncated subrecord")
            fields[tag]=buf[i:i+n];i+=n
        yield kind,form,fields

def plain(fields,tag):
    return fields.get(tag,b"").rstrip(b"\0").decode("cp1252",errors="replace").strip()

def catalogue(skills,library):
    books=[]
    for kind,_,f in unpack(skills):
        ed=plain(f,b"EDID")
        if kind!=b"NOTE" or ed not in SKILLS:continue
        slot,form,skill,note=SKILLS[ed]
        title=plain(f,b"FULL").removeprefix("Excerpt: ").strip()
        paragraphs=[x.strip() for x in re.split(r"\n\s*\n",plain(f,b"TNAM").replace("\r","")) if x.strip()]
        if not paragraphs or paragraphs[0]!="Excerpt: "+title: raise ValueError(ed)
        books.append(dict(slot=slot,title=title,form=form,skill=skill,source="skills",paragraphs=paragraphs[1:],note=note))
    if len(books)!=len(SKILLS):raise ValueError("Missing expected skill excerpts")
    copies={}; stories=[]
    for kind,form,f in unpack(library):
        ed=plain(f,b"EDID")
        if kind==b"MISC":
            copies[ed.lower()]=form
        if kind!=b"BOOK":continue
        parser=BookHTML();parser.feed(plain(f,b"DESC"));parser.close()
        paragraphs=parser.paragraphs()
        if not paragraphs:continue
        stories.append(dict(slot=100000+(form&0xFFFFFF),title=plain(f,b"FULL"),record=ed,form=form,
                           model=plain(f,b"MODL"),source="library",paragraphs=paragraphs))
    for b in stories:b["copy"]=copies.get((b["record"]+"MISC").lower(),0)
    books.extend(stories)
    if len({b["slot"] for b in books})!=len(books):raise ValueError("Duplicate book slot")
    return sorted(books,key=lambda b:b["slot"])
