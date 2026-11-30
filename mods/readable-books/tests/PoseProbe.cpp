// Only built by the isolated lab. Sample TTWVR's physical pickup point.
#include "../src/Api.h"
#include "../src/HostLayout.h"
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <cstring>
#ifndef RBR_PROBE_HAND
#define RBR_PROBE_HAND 0
#endif
namespace {
using Ptr=unsigned char*;
template<class T> T at(Ptr p,unsigned offset) {T v{};if(p) std::memcpy(&v,p+offset,sizeof v);return v;}
Ptr shape(Ptr node,const char* wanted) {
    if (!node) return nullptr;
    auto name=at<const char*>(node,8);
    if (name && !std::strcmp(name,wanted)) return node;
    if (at<unsigned>(at<Ptr>(node,0),0xc)!=0x6815c0) return nullptr;
    auto children=at<Ptr*>(node,0xa0);
    for(unsigned i=0;children && i<at<unsigned short>(node,0xa6);i++)
        if(auto found=shape(children[i],wanted)) return found;
    return nullptr;
}
const char* texture(Ptr ref,const char* target) {
    Ptr node=at<Ptr>(at<Ptr>(ref,0x64),0x14);
    Ptr shader=at<Ptr>(shape(node,target),0xa8);
    Ptr tex=at<Ptr>(at<Ptr>(shader,0xac),0);
    auto path=at<const char*>(tex,0x30);
    return path?path:"-";
}
void __cdecl sample(Message* msg) {
    if (msg->type!=20) return;
    static unsigned next;
    if (GetTickCount()-next>0x7fffffffU) return;
    next=GetTickCount()+90;
    auto host=(unsigned char*)GetModuleHandleA("TTWVR.dll");
    if (!host) return;
    auto nt=(IMAGE_NT_HEADERS32*)(host+((IMAGE_DOS_HEADER*)host)->e_lfanew);
    for (auto b:controller::builds) {
        if (nt->FileHeader.TimeDateStamp!=b.timestamp || nt->OptionalHeader.SizeOfImage!=b.imageSize) continue;
        float pos[3]{},matrix[9]{};
        using Fn=bool(__thiscall*)(unsigned char*,int,int,float*,float*);
        if (!((Fn)(host+b.physicalPose))(host+b.manager,RBR_PROBE_HAND,0,pos,matrix)) return;
        if (auto f=std::fopen("RBRLabPose.txt","w")) {
            std::fprintf(f,"%.4f %.4f %.4f %u %u",pos[0],pos[1],pos[2],(unsigned)host[b.primary.active],(unsigned)host[b.secondary.active]);Ptr held=host[b.primary.active]?at<Ptr>(host,b.primary.object):nullptr;
            if(!held && host[b.secondary.active]) held=at<Ptr>(host,b.secondary.object);
            std::fprintf(f," %s %s",texture(held,"RBRInk-1_1_0"),texture(held,"RBRInk1_1_0"));std::fclose(f);
        }
        break;
    }
}
}
extern "C" __declspec(dllexport) bool NVSEPlugin_Query(const NVSE* n, Info* info) {
    *info={1,"RBR Lab Pose",1};return !n->isEditor && n->runtime==0x040020d0;
}
extern "C" __declspec(dllexport) bool NVSEPlugin_Load(const NVSE* n) {
    return ((Messages*)n->query(2))->listen(n->handle(),"NVSE",sample);
}
