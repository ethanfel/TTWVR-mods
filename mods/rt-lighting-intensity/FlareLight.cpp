// SPDX-License-Identifier: GPL-3.0-only
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include "FlareLight.h"
#include "ScriptInterface.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {
using Ptr = BYTE*;
template<class T> T get(const BYTE* object, unsigned offset) {
    T value{};
    if (object) std::memcpy(&value,object+offset,sizeof value);
    return value;
}
struct Lamp { float xyz[3], radius, rgb[3], size; unsigned flags, other[3]; };
static_assert(sizeof(Lamp)==48 && offsetof(Lamp,rgb)==16 && offsetof(Lamp,flags)==32);
struct Found { Ptr insertion, match; };
// The lamp collector maps each point light to its 48-byte row, then one copy sends all rows to the
// ray tracer. Only that outbound copy is adjusted. The engine's lamps and source rows stay untouched.
struct Layout {
    unsigned timestamp, imageSize, copy, find, map, lamps, collector, copySize, copyCall;
    unsigned hash; // Zero where the host has the hash inline.
};
constexpr Layout layouts[]={
    {0x6b28607c,0x220d000,0x65ebc0,0x4e8320,0x2125dcc,0x2125db4,0x4f3c39,0x51d2cf,0x51d2ea,0},
    {0x6b0f3ded,0x20eb000,0x281ff,0x1d232,0x200dcec,0x200dcd4,0x71e684,0x7503bf,0x7503da,0x218a5},
};
const Layout* layout;
using Copy = void* (__cdecl*)(void*,const void*,size_t);
using Hash = unsigned (__cdecl*)(const Ptr*);
using Find = Found* (__thiscall*)(void*,Found*,const Ptr*,unsigned);
Copy nativeCopy;
Hash hashNode;
Find findNode;
Ptr host;
volatile float* gain;
Scripts* script;
void (*logText)(const char*);
void *countItems, *readEmitter;
unsigned flareId;
bool inGame, attempted, usable;
ULONGLONG nextScan;
int cursor, remaining;
SRWLOCK pinsLock = SRWLOCK_INIT;
std::vector<Ptr> active, pending; // Both lists own NiRefObject references.
std::atomic<unsigned> publishedCount{}, matched{};
unsigned lastMatched, lastDiscovered;
float lastLoggedGain = -1;

// These are temporary render-source identities. Do not retain scene references across save loads.
void release(std::vector<Ptr>& list) {
    for (auto object : list) {
        if (!InterlockedDecrement(reinterpret_cast<volatile LONG*>(object+4))) {
            using Free = void (__thiscall*)(Ptr);
            get<Free>(get<Ptr>(object,0),4)(object);
        }
    }
    list.clear();
}
void publish() {
    AcquireSRWLockExclusive(&pinsLock);
    pending.swap(active);
    publishedCount.store(static_cast<unsigned>(active.size()),std::memory_order_relaxed);
    if (active.empty()) matched.store(0,std::memory_order_relaxed);
    ReleaseSRWLockExclusive(&pinsLock);
    release(pending);
}
void clearSources() {
    release(pending);
    publish();
    remaining=cursor=0;
    nextScan=0;
    matched=0; lastMatched=lastDiscovered=0; lastLoggedGain=-1;
}
void collect(Ptr ref) {
    if (!ref || ref[4]!=0x3a || (get<unsigned>(ref,8)&0x820)) return;
    auto base=get<Ptr>(ref,0x20);
    if (!base || get<unsigned>(base,0xc)!=flareId) return;
    auto root=get<Ptr>(get<Ptr>(ref,0x64),0x14);
    if (!root) return;
    using AsNode=Ptr (__thiscall*)(Ptr);
    auto node=get<AsNode>(get<Ptr>(root,0),12)(root);
    auto children=get<Ptr*>(node,0xa0);
    unsigned used=get<unsigned short>(node,0xa6);
    if (!children || used>get<unsigned short>(node,0xa4)) return;
    for (unsigned i=0;i<used;++i) {
        auto point=children[i];
        if (get<uintptr_t>(point,0)!=0x109dd0c ||
            std::find(pending.begin(),pending.end(),point)!=pending.end()) continue;
        pending.push_back(point);
        InterlockedIncrement(reinterpret_cast<volatile LONG*>(point+4));
    }
}
unsigned roadFormId() {
    auto data=*reinterpret_cast<Ptr*>(0x11c3f2c);
    const auto count=get<unsigned>(data,0x218);
    for (unsigned i=0;i<std::min(count,255u);++i) {
        auto mod=get<Ptr>(data,0x21c+i*4);
        if (mod && mod[0x40c]==i && !_stricmp(reinterpret_cast<const char*>(mod+0x20),"TTWVRFieldLights.esp"))
            return (i<<24)|0x821;
    }
    return 0;
}
void scan() {
    const auto now=GetTickCount64();
    if (!remaining) {
        if (now<nextScan) return;
        nextScan=now+250;
        Value count{};
        if (!script->call(countItems,nullptr,nullptr,&count,0) || count.type!=1 ||
            !std::isfinite(count.num) || count.num<0 || count.num>INT32_MAX) {
            clearSources(); nextScan=now+1000; return;
        }
        remaining=static_cast<int>(count.num); cursor=0;
    }
    // A long-running save may contain many registered items. Spread the lookups over game ticks.
    for (int i=0;i<8 && remaining;++i,--remaining,++cursor) {
        Value emitter{};
        if (script->call(readEmitter,nullptr,nullptr,&emitter,1,cursor) && emitter.type==2) collect(emitter.form);
    }
    if (!remaining) {
        publish();
        auto n=matched.load(std::memory_order_relaxed);
        auto discovered=publishedCount.load(std::memory_order_relaxed);
        auto current=*gain;
        if (n!=lastMatched || discovered!=lastDiscovered || (n && current!=lastLoggedGain)) {
            char line[128];
            std::snprintf(line,sizeof line,"Field Lights: %u live flare nodes, %u matched RT rows, room gain %.0f%%.",discovered,n,current*100.);
            logText(line); lastMatched=n; lastDiscovered=discovered; lastLoggedGain=current;
        }
    }
}
int rowFor(Ptr point) {
    Found result{};
    findNode(host+layout->map,&result,&point,hashNode(&point));
    if (!result.match || get<Ptr>(result.match,8)!=point) return -1;
    return get<int>(result.match,12);
}
void* __cdecl copyLights(void* dest,const void* source,size_t bytes) {
    void* out=nativeCopy(dest,source,bytes);
    if (!publishedCount.load(std::memory_order_relaxed)) return out;
    const auto begin=get<Lamp*>(host,layout->lamps);
    const auto end=get<uintptr_t>(host,layout->lamps+4);
    const auto addr=reinterpret_cast<uintptr_t>(begin);
    if (source!=begin || !dest || dest==source || end<addr || bytes>end-addr ||
        bytes%sizeof(Lamp) || bytes/sizeof(Lamp)>16384) return out;
    const float room=*gain;
    const bool adjustable=std::isfinite(room) && room>=.05f && room<=1.50f && room!=1.f;
    auto rows=static_cast<Lamp*>(out);
    unsigned n=0;
    AcquireSRWLockShared(&pinsLock);
    for (auto point : active) {
        int i=rowFor(point);
        if (i<0 || static_cast<size_t>(i)>=bytes/sizeof(Lamp)) continue;
        if (adjustable) for (float& component : rows[i].rgb) component/=room;
        ++n;
    }
    matched.store(n,std::memory_order_relaxed);
    ReleaseSRWLockShared(&pinsLock);
    return out;
}
// FNV-1a over the pointer bytes, as the host's std::hash does.
unsigned __cdecl hashPointer(const Ptr* key) {
    const auto value=reinterpret_cast<uintptr_t>(*key);
    unsigned hash=0x811c9dc5u;
    for (int shift=0;shift<32;shift+=8) hash=(hash^((value>>shift)&0xffu))*0x01000193u;
    return hash;
}
bool calls(const BYTE* site,const BYTE* target) {
    return site[0]==0xe8 && site+5+get<int>(site,1)==target;
}
bool install(Ptr b) {
    const auto* dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(b);
    if (!b || dos->e_magic!=IMAGE_DOS_SIGNATURE) return false;
    const auto* nt=reinterpret_cast<const IMAGE_NT_HEADERS32*>(b+dos->e_lfanew);
    if (nt->Signature!=IMAGE_NT_SIGNATURE || nt->FileHeader.Machine!=IMAGE_FILE_MACHINE_I386) return false;
    layout=nullptr;
    for (const auto& candidate:layouts)
        if (nt->FileHeader.TimeDateStamp==candidate.timestamp && nt->OptionalHeader.SizeOfImage==candidate.imageSize)
            layout=&candidate;
    if (!layout) return false;
    // mov ecx,map; push hash; lea eax,[key]; push; lea eax,[result]; push; call find; cmp [eax+4],0
    const BYTE* collector=b+layout->collector;
    const BYTE keyAndResult[]={0x50,0x8d,0x44,0x24};
    const BYTE missing[]={0x83,0x78,0x04,0x00};
    if (collector[0]!=0xb9 || get<Ptr>(collector,1)!=b+layout->map ||
        std::memcmp(collector+5,keyAndResult,sizeof keyAndResult) || std::memcmp(collector+10,keyAndResult,sizeof keyAndResult) ||
        collector[15]!=0x50 || !calls(collector+16,b+layout->find) || std::memcmp(collector+21,missing,sizeof missing)) return false;
    if (layout->hash) {
        const BYTE key[]={0x8d,0x44,0x24,0x04,0x50};
        if (std::memcmp(collector-13,key,sizeof key) || !calls(collector-8,b+layout->hash)) return false;
    } else {
        // movzx eax,al; xor eax,offset basis; imul ecx,eax,prime ... imul eax,ecx,prime
        const BYTE begin[]={0x0f,0xb6,0xc0,0x35,0xc5,0x9d,0x1c,0x81,0x69,0xc8,0x93,0x01,0x00,0x01};
        const BYTE finish[]={0x69,0xc1,0x93,0x01,0x00,0x01};
        if (std::memcmp(collector-53,begin,sizeof begin) || std::memcmp(collector-6,finish,sizeof finish)) return false;
    }
    const BYTE copySize[]={0x8d,0x04,0x76,0xc1,0xe0,0x04,0x50};
    auto* call=b+layout->copyCall;
    const BYTE* size=b+layout->copySize;
    if (std::memcmp(size,copySize,sizeof copySize) || size[13]!=0xff || size[14]!=0x35 ||
        get<Ptr>(size,15)!=b+layout->lamps || !calls(call,b+layout->copy) ||
        call[-1]!=0x50 || call[5]!=0x83 || (reinterpret_cast<uintptr_t>(call)-2)%8) return false;
    nativeCopy=reinterpret_cast<Copy>(b+layout->copy);
    hashNode=layout->hash ? reinterpret_cast<Hash>(b+layout->hash) : hashPointer;
    findNode=reinterpret_cast<Find>(b+layout->find);
    host=b;
    // The operand lies inside one aligned 8-byte block, so another thread never sees half of it.
    auto* site=call-2;
    LONG64 before, after;
    std::memcpy(&before,site,8); after=before;
    const auto relative=reinterpret_cast<uintptr_t>(&copyLights)-reinterpret_cast<uintptr_t>(call+5);
    std::memcpy(reinterpret_cast<BYTE*>(&after)+3,&relative,4);
    DWORD old,ignored;
    if (!VirtualProtect(site,8,PAGE_EXECUTE_READWRITE,&old)) return false;
    const bool success=InterlockedCompareExchange64(reinterpret_cast<volatile LONG64*>(site),after,before)==before;
    if (success) FlushInstructionCache(GetCurrentProcess(),site,8);
    VirtualProtect(site,8,old,&ignored);
    return success;
}
}
extern "C" bool flareLightStart(void* renderer,void* scripts,volatile float* roomGain,void (*logger)(const char*)) {
    script=static_cast<Scripts*>(scripts); gain=roomGain; logText=logger;
    return script && script->call && script->compile && gain && logText && install(static_cast<Ptr>(renderer));
}
extern "C" void flareLightMessage(unsigned type,const void* data) {
    switch (type) {
    case 1: case 2: case 6: case 7: case 8: case 14:
        clearSources();
        inGame=type==14 || (type==8 && data!=nullptr);
        break;
    case 20:
        if (!inGame) break;
        if (!attempted) {
            attempted=true;
            flareId=roadFormId();
            if (!flareId) { logText("Field Lights: TTWVRFieldLights.esp not loaded."); break; }
            countItems=script->compile("begin Function {}\n SetFunctionValue (player.AuxVarSize \"_FieldLightsWorld1\")\nend");
            readEmitter=script->compile("int i\nref item\nref lamp\nbegin Function {i}\n let item := player.AuxVarGetRef \"_FieldLightsWorld1\" i\n if eval item\n  let lamp := item.AuxVarGetRef \"_FieldLightsEmitter1\" 0\n endif\n SetFunctionValue lamp\nend");
            usable=countItems && readEmitter;
            logText(usable ? "Field Lights: watching FLRoad emitters." : "Field Lights: emitter query unavailable.");
        }
        if (usable) scan();
        break;
    }
}
