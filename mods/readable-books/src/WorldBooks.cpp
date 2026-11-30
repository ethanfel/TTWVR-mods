// SPDX-License-Identifier: GPL-3.0-only
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <vector>
#include <cstdint>
#include "Api.h"
#include "HostLayout.h"

namespace {
using Ptr = unsigned char*;
template<class T> T read(Ptr p, unsigned offset) {
    T value{};
    if (p) std::memcpy(&value, p + offset, sizeof value);
    return value;
}
controller::Host host;
Scripts* scripts;
void *updateScript, *closeScript;
struct Book { unsigned slot, spreads, art; };
constexpr struct { unsigned base, art; } preWarForms[] = {
#include "PreWarForms.inc"
};
struct Binding { Book book; Ptr readEdition{}; bool spent{}; };
std::unordered_map<unsigned,Binding> objects;
std::vector<Book> genericShelf;
bool loaded, active, ready;
int lastHand;
unsigned lastId;
void trace(const char* reason, unsigned id = 0, int hand = -1) {
    if (auto f=std::fopen("TTWVRReadableBooks.log","a")) {
        std::fprintf(f,"%lu %s ref=%08x hand=%d ttwvr=%s\n",GetTickCount(),reason,id,hand,host.layout->version);
        std::fclose(f);
    }
}
bool matchesBackend(Ptr base, const controller::Backend& backend) {
    const unsigned char valid[]={0x88,backend.modRM,0x2c,0x01,0,0};
    return std::memcmp(base+backend.validStore,valid,sizeof valid)==0;
}
controller::Host findHost() {
    auto p=reinterpret_cast<Ptr>(GetModuleHandleW(L"TTWVR.dll"));
    if (!p) return {};
    auto nt=reinterpret_cast<IMAGE_NT_HEADERS32*>(p+reinterpret_cast<IMAGE_DOS_HEADER*>(p)->e_lfanew);
    for (const auto& b:controller::builds)
        if (b.timestamp==nt->FileHeader.TimeDateStamp && b.imageSize==nt->OptionalHeader.SizeOfImage &&
            matchesBackend(p,b.xr) && matchesBackend(p,b.vr)) return {p,&b};
    return {};
}
Ptr held(int h) {
    for (auto slot:{host.layout->primary,host.layout->secondary}) {
        if (host.base[slot.active] && read<int>(host.base,slot.hand)==h)
            return read<Ptr>(host.base,slot.object);
    }
    return nullptr;
}
Binding binding(Ptr ref) {
    if (!ref || read<unsigned char>(ref,4)!=0x3a || (read<unsigned>(ref,8)&0x820)) return {};
    auto base=read<Ptr>(ref,0x20);
    if (!base) return {};
    unsigned id=read<unsigned>(base,0x0c);
    auto it=objects.find(id);
    if (it!=objects.end()) return it->second;
    if (genericShelf.empty()) return {};
    for (const auto& form : preWarForms) {
        if (id != form.base) continue;
        // Keep each world's copy on its original reading across pickups and reloads.
        unsigned seed=read<unsigned>(ref,0xc)&0xffffff;
        seed^=seed>>16; seed*=0x7feb352du; seed^=seed>>15;
        Book book=genericShelf[seed%genericShelf.size()];
        book.art=form.art;
        return {book,nullptr,false};
    }
    return {};
}
bool runValue(const char* body, Value& result) {
    auto script=scripts->compile(body);
    return script && scripts->call(script,nullptr,nullptr,&result,0);
}
bool readCatalogue(const char* path,bool skills,int libraryIndex) {
    FILE* file=std::fopen(path,"r");
    if (!file) return true; // Only the selected pack's index is installed.
    unsigned slot,spreads,art,base,copy,stock;
    bool valid=true;
    while (std::fscanf(file,"%u %u %u %x %x %x",&slot,&spreads,&art,&base,&copy,&stock)==6) {
        Book book{slot,spreads,art};
        if (skills) {
            char script[128];
            std::snprintf(script,sizeof script,"begin Function {}\n SetFunctionValue RBRRead%u\nend",slot);
            Value edition{};
            if (!runValue(script,edition) || edition.type!=2 || !edition.object) {valid=false;break;}
            objects[base]={book,edition.object,false};
            objects[read<unsigned>(edition.object,0xc)]={book,edition.object,true};
        } else {
            genericShelf.push_back(book);
            if (stock) objects[stock]={book,nullptr,false};
            if (libraryIndex>=0 && libraryIndex<255) {
                const unsigned module=unsigned(libraryIndex)<<24;
                objects[module|(base&0xffffff)]={book,nullptr,false};
                if (copy) objects[module|(copy&0xffffff)]={book,nullptr,false};
            }
        }
    }
    valid=valid && std::feof(file);
    std::fclose(file);
    return valid;
}
bool setup() {
    host=findHost();
    if (!host) return false;
    if (!updateScript) updateScript=scripts->compile("ref item\nint slot\nint hand\nint freeHand\nint art\nint spreads\nint spent\nbegin Function {item slot hand freeHand art spreads spent}\n SetFunctionValue (Call (CompileScript \"RBR/World.txt\") item slot hand freeHand art spreads spent)\nend");
    if (!closeScript) closeScript=scripts->compile("begin Function {}\n Call (CompileScript \"RBR/Close.txt\")\nend");
    Value library{};
    if (!updateScript || !closeScript || !runValue("begin Function {}\n SetFunctionValue (GetModIndex \"NewVegasLibraryProject.esm\")\nend",library) || library.type!=1) return false;
    objects.clear(); genericShelf.clear();
    return readCatalogue("Data/NVSE/Plugins/TTWVRReadableBooks/Skills.tsv",true,-1)
        && readCatalogue("Data/NVSE/Plugins/TTWVRReadableBooks/Library.tsv",false,int(library.number))
        && (!objects.empty() || !genericShelf.empty());
}
void tick() {
    if (!loaded) return;
    if (!ready) {
        static ULONGLONG retry{};
        if (GetTickCount64()<retry) return;
        retry=GetTickCount64()+1000;
        ready=setup();
        if (!ready) return;
        trace("world_reader_ready");
    }
    Ptr hands[]={held(0),held(1)};
    int h=lastHand;
    Binding entry=binding(hands[h]);
    if (!entry.book.slot) { h=1-h; entry=binding(hands[h]); }
    Ptr ref=hands[h];
    unsigned slot=entry.book.slot;
    unsigned id=slot ? read<unsigned>(ref,0xc) : 0;
    const bool switchedHands=active && id==lastId && h!=lastHand;
    if (active && id!=lastId) {
        Value unused{};
        scripts->call(closeScript,nullptr,nullptr,&unused,0);
        trace("released",lastId,lastHand);
        active=false;
    }
    if (!slot) return;
    if (!active) trace("grabbed",id,h);
    lastHand=h;lastId=id;active=true;
    Value result{};
    if (!scripts->call(updateScript,nullptr,nullptr,&result,7,ref,slot,h,int(!hands[1-h] && !switchedHands),entry.book.art,entry.book.spreads,int(entry.spent)) || result.type!=1 || result.number!=1 || !entry.readEdition || entry.spent) return;
    // Both editions share the same collision and model. Preserve the body's
    // grab constraint and velocity, including a release on the completion frame.
    Ptr replacement=entry.readEdition;
    std::memcpy(ref+0x20,&replacement,sizeof replacement);
    using Mark=void(__thiscall*)(Ptr,unsigned);
    read<Mark>(read<Ptr>(ref,0),0x48)(ref,1u<<7); // CHANGE_REFR_BASEOBJECT
    trace("finished",id,h);
}
void __cdecl message(Message* m) {
    switch(m->type) {
        case 1: case 2: case 6: case 7: loaded=false; ready=false; active=false; break;
        case 8: case 14: loaded=m->type==14 || m->data; ready=false; active=false; lastId=0; break;
        case 20: tick(); break;
    }
}
}
extern "C" __declspec(dllexport) bool NVSEPlugin_Query(const NVSE* n, Info* info) {
    if (!n || !info) return false;
    *info={1,"TTWVR Readable Books",1010901};
    return !n->isEditor && n->runtime==0x040020d0;
}
extern "C" __declspec(dllexport) bool NVSEPlugin_Load(const NVSE* n) {
    scripts=static_cast<Scripts*>(n->query(6));
    auto messages=static_cast<Messages*>(n->query(2));
    return scripts && scripts->compile && scripts->call && messages && messages->listen(n->handle(),"NVSE",message);
}
