// SPDX-License-Identifier: GPL-3.0-only
// FalloutNV 1.4.0.525. Samples the player base on the xNVSE game-thread message.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace {
struct NVSE { unsigned version, runtime, editor, isEditor; void *add, *opcode;
    void* (__cdecl* query)(unsigned); unsigned (__cdecl* handle)(); };
struct Info { unsigned version; const char* name; unsigned build; };
struct Message { const char* sender; unsigned type, length; void* data; };
struct Messages { unsigned version; bool (__cdecl* listen)(unsigned,const char*,void (__cdecl*)(Message*)); };
struct Value { double number; unsigned char type; };
struct Scripts { bool (__cdecl* call)(void*,void*,void*,Value*,unsigned char,...);
    void *params,*extract,*format,*callAlt; void* (__cdecl* compile)(const char*); };

Scripts* scripts;
void* publishTag;
bool inWorld=false, sent=false;
ULONGLONG nextCheck=0;
std::array<float,130> previous{};
constexpr char temp[]="WebcamWalkFace.tmp", destination[]="WebcamWalkFace.bin";

bool capture(std::array<float,130>& values) {
    // TESObjectREFR::baseForm and TESNPC::faceGenData, as used by JIP LN's AppearanceUndo.
    const auto player=*reinterpret_cast<const unsigned char* const*>(0x11dea3c);
    if (!player) return false;
    const auto npc=*reinterpret_cast<const unsigned char* const*>(player+0x20);
    if (!npc || *reinterpret_cast<const unsigned*>(npc+0x0c)!=7) return false;
    unsigned offset=0;
    constexpr unsigned counts[]={50,30,50};
    for (unsigned i=0;i<3;++i) {
        const auto src=*reinterpret_cast<const float* const*>(npc+0x134+0x20*i+0x0c);
        SIZE_T copied=0;
        const auto size=counts[i]*sizeof(float);
        if (!src || !ReadProcessMemory(GetCurrentProcess(),src,values.data()+offset,size,&copied) || copied!=size) return false;
        offset+=counts[i];
    }
    for (float value:values) if (!std::isfinite(value)) return false;
    return true;
}

bool store(const char* tag,const std::array<float,130>& values) {
    auto f=std::fopen(temp,"wb");
    if (!f) return false;
    bool written=std::fwrite("WWFG0001",1,8,f)==8 && std::fwrite(tag,1,16,f)==16 &&
                 std::fwrite(values.data(),sizeof(float),values.size(),f)==values.size();
    if (std::fclose(f)!=0 || !written || !MoveFileExA(temp,destination,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)) {
        DeleteFileA(temp); return false;
    }
    return true;
}

void __cdecl message(Message* m) {
    if (!m) return;
    switch(m->type) {
    case 1: case 2: case 6: case 7: case 8: case 14:
        inWorld=m->type==14 || (m->type==8 && m->data);
        sent=false; nextCheck=0; return;
    case 20: break;
    default: return;
    }
    if (!inWorld || GetTickCount64()<nextCheck) return;
    nextCheck=GetTickCount64()+1000;
    if (!publishTag) publishTag=scripts->compile("string_var tag\nint written\nbegin Function {tag}\n let written := player.AuxVarSetStr \"*_WebcamWalkFace\" \"$tag\"\n SetFunctionValue 1\nend");
    std::array<float,130> values;
    if (!publishTag || !capture(values) || (sent && values==previous)) return;
    // The reporter includes this token in the same snapshot as race, hair and equipment.
    std::uint64_t hash=14695981039346656037ULL;
    for (std::size_t i=0;i<sizeof(values);++i)
        hash=(hash^reinterpret_cast<const unsigned char*>(values.data())[i])*1099511628211ULL;
    char tag[17]; std::snprintf(tag,sizeof(tag),"%016llx",static_cast<unsigned long long>(hash));
    Value result{};
    if (store(tag,values) && scripts->call(publishTag,nullptr,nullptr,&result,1,tag) && result.type==1 && result.number==1) {
        previous=values; sent=true;
    }
}
}
extern "C" __declspec(dllexport) bool NVSEPlugin_Query(const NVSE* n, Info* info) {
    if (!n || !info) return false;
    *info={1,"Webcam Walk Avatar Face",1};
    return !n->isEditor && n->runtime==0x040020d0;
}
extern "C" __declspec(dllexport) bool NVSEPlugin_Load(const NVSE* n) {
    scripts=static_cast<Scripts*>(n->query(6));
    const auto messages=static_cast<Messages*>(n->query(2));
    return scripts && scripts->call && scripts->compile && messages && messages->listen(n->handle(),"NVSE",message);
}
