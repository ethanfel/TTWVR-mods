// SPDX-License-Identifier: GPL-3.0-only
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <cwchar>
#include "BodyTrace.h"
#include "Game.h"
#include "HostLayout.h"

namespace bodytrace {
namespace {
using game::Ptr;
constexpr char path[]="Data/NVSE/Plugins/TTWVRBodyTracking.log";
constexpr char previous[]="Data/NVSE/Plugins/TTWVRBodyTracking.previous.log";
bool enabled;
std::atomic<bool> collecting{};
Ptr base,xrTable,settings;
bool bodyLayout;
const host::detail::ClassicLayout* layout;
HANDLE file=INVALID_HANDLE_VALUE;
DWORD lastWrite{},lastLoad{},loadNumber{},sequence{};
bool afterLoad{},inGame{};

struct Pose {
    Vec p;
    float q[4]{};
    unsigned char valid{},tracked{},pad[2]{};
};
static_assert(sizeof(Pose)==32);
struct Joint { const char* name; int runtime,bone; };
// XR_FB_body_tracking uses the first 70 joints. The ankle indices belong
// to XR_META_body_tracking_full_body. Negative bone indices use the wrist table.
constexpr Joint joints[]={{"head",7,5},{"torso",5,3},{"hips",1,0},
    {"L_upper_arm",10,8},{"R_upper_arm",15,9},{"L_wrist",19,-1},{"R_wrist",45,-2},
    {"L_foot",73,14},{"R_foot",80,15}};
constexpr size_t count=sizeof joints/sizeof joints[0];
struct InputFrame {
    DWORD tick{};
    bool sampled{},ok{},xr{};
    Pose devices[3]{},body[count]{};
    const char* source="unavailable";
    int joints{},tracker{-1};
    const char* floor="unavailable";
    float confidence{};
};
SRWLOCK inputLock=SRWLOCK_INIT;
InputFrame inputs[2];

struct Block {
    char text[8192]{};
    size_t used{};
    void add(const char* fmt,...) {
        va_list ap; va_start(ap,fmt);
        int n=std::vsnprintf(text+used,sizeof text-used,fmt,ap); va_end(ap);
        if(n>0) used+=std::min(size_t(n),sizeof text-used-1);
    }
    void write() const {
        if(file==INVALID_HANDLE_VALUE) return;
        DWORD written; WriteFile(file,text,static_cast<DWORD>(used),&written,nullptr);
    }
};
void timeLabel(Block& out) {
    SYSTEMTIME t; GetLocalTime(&t);
    out.add("%04u-%02u-%02uT%02u:%02u:%02u.%03u",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,t.wMilliseconds);
}
void appendPose(Block& out,const char* name,const Pose& p) {
    bool finite=p.p.valid();
    float norm=0;
    for(float v:p.q) norm+=v*v;
    if(!p.valid || !finite || !(norm>.8f && norm<1.2f)) {out.add(" %s=missing",name);return;}
    out.add(" %s=%.4f,%.4f,%.4f/%.4f,%.4f,%.4f,%.4f/%u",name,p.p.x,p.p.y,p.p.z,
        p.q[0],p.q[1],p.q[2],p.q[3],unsigned(p.tracked));
}
void calibration(Block& out) {
    wchar_t docs[MAX_PATH],state[MAX_PATH];
    if(FAILED(SHGetFolderPathW(nullptr,CSIDL_PERSONAL,nullptr,SHGFP_TYPE_CURRENT,docs))) return;
    if(std::swprintf(state,MAX_PATH,L"%ls\\My Games\\FalloutNV\\TTWVR.state",docs)<0) return;
    for(auto key:{L"SavedArm",L"SolvedForearm"}) {
        wchar_t value[192]{};
        GetPrivateProfileStringW(key,L"1",L"unavailable",value,192,state);
        out.add(" %ls=\"%ls\"",key,value);
    }
}
}
void configure() {
    enabled=GetPrivateProfileIntA("Diagnostics","BodyTrackingTrace",0,
        ".\\Data\\NVSE\\Plugins\\TTWVRFieldWeaponsClassic.ini")!=0;
    if(!enabled) return;
    // Keep the preceding session. Refuse to truncate the current log when rotation fails.
    bool moved=MoveFileExA(path,previous,MOVEFILE_REPLACE_EXISTING)!=0;
    file=CreateFileA(path,GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_DELETE,nullptr,
        moved?CREATE_NEW:OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    LARGE_INTEGER end{};
    if(file!=INVALID_HANDLE_VALUE && !SetFilePointerEx(file,end,nullptr,FILE_END)) {
        CloseHandle(file);file=INVALID_HANDLE_VALUE;
    }
    Block b; b.add("session local=");timeLabel(b);
    b.add(" pid=%lu devices=tracking_metres/quat_xyzw/tracked host_body=tracking_metres/quat_xyzw/tracked"
          " avatar=world_game_units/rotation_matrix_row_major/scale timestamps=uptime_ms\r\n",GetCurrentProcessId());
    b.write();
}
void attach(Ptr module,Ptr table,const host::detail::NativeLayout& host) {
    if(!enabled) return;
    base=module; xrTable=table; layout=&host.classic;
    // The host passes a member of the XR device to its body update. The synthesized
    // and XR branches explicitly tag the output; both copy into the same joint arrays.
    bodyLayout=!std::memcmp(base+layout->bodyUse,"\x8d\x8e",2)
            && game::field<unsigned>(base,layout->bodyUse+2)==layout->body
            && !std::memcmp(base+layout->synthesized,"\xc6\x83\xbc\x09\x00\x00\x01",7)
            && !std::memcmp(base+layout->tracked,"\xc6\x86\xc8\x09\x00\x00\x01",7);
    if(!std::memcmp(base+layout->cameraTrackingWrite,"\x88\x51\x55",3) &&
       base[layout->fullBodyRead]==0x8a && base[layout->fullBodyRead+1]==layout->fullBodyOpcode &&
       game::field<unsigned>(base,layout->fullBodyRead+2)==layout->fullBody)
        settings=reinterpret_cast<Ptr (__cdecl*)()>(base+host.settings)();
    collecting.store(true);
}
void poll(void* device,Ptr frame,bool ok,bool xr,bool timed) {
    if(!collecting.load(std::memory_order_acquire) || !TryAcquireSRWLockExclusive(&inputLock)) return;
    auto& s=inputs[timed]; DWORD now=GetTickCount(); bool valid=ok && frame && frame[0x12c];
    if(!s.sampled || now-s.tick>=40 || s.ok!=valid || s.xr!=xr) {
        s={};s.sampled=true;s.tick=now;s.xr=xr;s.ok=valid;
        if(valid) {
            for(int i=0;i<3;i++) std::memcpy(&s.devices[i],frame+i*0x40,sizeof(Pose));
            if(xr && bodyLayout && game::ptr(static_cast<Ptr>(device),0)==xrTable) {
                Ptr body=static_cast<Ptr>(device)+layout->body;
                s.tracker=game::field<unsigned long long>(body,0x10)!=0;
                s.joints=game::field<int>(body,0x9b4);
                s.source="inactive";
                if(body[0x9bc] && s.joints>0 && s.joints<=84) {
                    if(body[0x9c8]) {
                        s.source="head_controllers";
                        s.floor=game::field<unsigned long long>(body,0x2a10)?"play_space":"head_minus_1.65m";
                    } else if(s.tracker) s.source="openxr_body";
                    else if(game::ptr(body,0x2454)) s.source="vd_shared_body";
                    else s.source="unknown";
                    s.confidence=game::field<float>(body,0x9b8);
                    for(size_t i=0;i<count;i++) {
                        int n=joints[i].runtime;
                        if(n>=s.joints) continue;
                        auto& p=s.body[i];
                        p.valid=body[0x960+n]&1;
                        p.tracked=(body[0x960+n]>>1)&1;
                        if(!p.valid) continue;
                        p.p=game::field<Vec>(body,0x30+n*12);
                        std::memcpy(p.q,body+0x420+n*16,sizeof p.q);
                    }
                }
            }
        }
    }
    ReleaseSRWLockExclusive(&inputLock);
}
void lifecycle(unsigned type,void* data,unsigned length) {
    if(!enabled) return;
    const char* name;
    switch(type) {
        case 6: ++loadNumber; name="before_load";break;
        case 3: name="save_read";break;
        case 8: name=data?"load_ok":"load_failed";break;
        case 14: ++loadNumber;name="new_game";break;
        case 1: case 2: case 7: name="exit";break;
        default: return;
    }
    DWORD now=GetTickCount();
    Block b; b.add("event=%s load=%lu tick=%lu local=",name,loadNumber,now);timeLabel(b);
    if(type==6 && data && length) {
        const char* value=static_cast<const char*>(data);
        size_t size=0;while(size<std::min(length,1024u) && value[size]) ++size;
        size_t start=size;while(start && value[start-1]!='\\' && value[start-1]!='/') --start;
        b.add(" save=\"%.*s\"",int(size-start),value+start);
    }
    if(type==6) {
        if(inGame && lastWrite) b.add(" before_sample=%lu before_age_ms=%lu",sequence,now-lastWrite);
        else b.add(" before_sample=none");
    }
    inGame=type==14 || (type==8 && data);
    if(inGame) {lastLoad=now;afterLoad=true;lastWrite=0;calibration(b);}
    AcquireSRWLockExclusive(&inputLock);inputs[0]={};inputs[1]={};ReleaseSRWLockExclusive(&inputLock);
    b.add("\r\n");b.write();
}
void sample(Ptr pc,bool timed) {
    if(!collecting.load(std::memory_order_acquire) || !inGame || file==INVALID_HANDLE_VALUE) return;
    DWORD now=GetTickCount();
    if(now-lastLoad>8000) afterLoad=false;
    if(lastWrite && now-lastWrite<(afterLoad?200u:500u)) return;
    lastWrite=now;
    AcquireSRWLockShared(&inputLock);InputFrame input=inputs[timed];ReleaseSRWLockShared(&inputLock);
    const bool fresh=input.sampled && now-input.tick<=250;
    const bool usable=fresh && input.ok;
    Block b;b.add("sample=%lu load=%lu tick=%lu after_load_ms=%lu route=%s backend=%s input_tick=%lu input_state=%s",
        ++sequence,loadNumber,now,now-lastLoad,timed?"scheduled":"regular",input.sampled?(input.xr?"OpenXR":"OpenVR"):"unknown",
        input.tick,!fresh?"stale":input.ok?"valid":"invalid");
    b.add(" camera_tracking=%d full_body=%d follow_setting_m=%.3f source=%s solver_floor=%s xr_tracker_created=%d joint_count=%d confidence=%.3f",
        settings?int(settings[0x55]):-1,settings?int(settings[layout->fullBody]):-1,game::field<float>(settings,0x70),
        usable?input.source:"unavailable",usable?input.floor:"unavailable",usable?input.tracker:-1,usable?input.joints:0,usable?input.confidence:0.f);
    auto playerPos=game::field<Vec>(pc,0x30);auto playerRot=game::field<Vec>(pc,0x24);
    b.add(" units_per_m=%.3f cell=%08x equipped=%08x player_xyz=%.3f,%.3f,%.3f player_angles_rad=%.4f,%.4f,%.4f bones_ready=%d\r\n",
        game::field<float>(base,layout->units),game::id(game::ptr(pc,0x40)),game::id(game::equipped(pc)),
        playerPos.x,playerPos.y,playerPos.z,playerRot.x,playerRot.y,playerRot.z,int(base[layout->bonesReady]!=0));
    b.add("devices");for(int i=0;i<3;i++) appendPose(b,i==0?"head":i==1?"L_grip":"R_grip",usable?input.devices[i]:Pose{});
    b.add("\r\nhost_body");for(size_t i=0;i<count;i++) appendPose(b,joints[i].name,usable?input.body[i]:Pose{});
    b.add("\r\navatar");
    for(const Joint& j:joints) {
        Ptr node=j.bone>=0?game::ptr(base,layout->bones+4*j.bone):game::ptr(base,layout->wrists+4*(-j.bone-1));
        float t[13]{}; // NiAVObject::m_worldTransform is rotation, translation, scale.
        if(!base[layout->bonesReady] || !node || !ReadProcessMemory(GetCurrentProcess(),node+0x68,t,sizeof t,nullptr) ||
           !std::all_of(t,t+13,[](float x){return std::isfinite(x);}) || !(t[12]>0)) {b.add(" %s=missing",j.name);continue;}
        b.add(" %s=%.3f,%.3f,%.3f/",j.name,t[9],t[10],t[11]);
        for(int i=0;i<9;i++) b.add(i?",%.4f":"%.4f",t[i]);
        b.add("/%.4f",t[12]);
    }
    b.add("\r\n");b.write();
}
}
