// SPDX-License-Identifier: GPL-3.0-only
#include <cstdio>
#include "Grip.h"
namespace grip {
namespace {
void* scripts[2][3][2]{};
void* fireScripts[2][2]{};
const char* names[2][2]={{"FLBodyLFlare","FLBodyLTorch"},{"FLBodyRFlare","FLBodyRTorch"}};
}
// Only the fifteen digit joints participate. Save the incoming animation on
// each frame and restore only rotations still owned by this presentation.
#include "FlarePose.inc"
void fingers(FingerFit& fit,world::Ptr wrist,int hand,bool holding){
    if(!holding && !fit.wrist)return;
    if(wrist!=fit.wrist)fit={};
    if(!wrist || (!holding && !fit.wrist))return;
    fit.wrist=wrist;
    bool changed=false;
    const char* digits[]={"Thumb1","Finger1","Finger2","Finger3","Finger4"};
    for(int digit=0;digit<5;++digit){
        world::Ptr parent=wrist;
        for(int joint=0;joint<3;++joint){
            char name[40];
            std::snprintf(name,sizeof(name),"Bip01 %c %s%s",hand?'R':'L',digits[digit],joint==2?"2":joint==1?"1":"");
            parent=world::named(parent,name);
            if(!parent)break;
            auto& saved=fit.joints[digit][joint];
            auto q=fingerRotations[hand][digit][joint];
            float x=q[0],y=q[1],z=q[2],w=q[3];
            const float curl[]={1-2*(y*y+z*z),2*(x*y-z*w),2*(x*z+y*w),
                                2*(x*y+z*w),1-2*(x*x+z*z),2*(y*z-x*w),
                                2*(x*z-y*w),2*(y*z+x*w),1-2*(x*x+y*y)};
            auto rotation=parent+0x34;
            bool ours=saved.node==parent && !std::memcmp(rotation,curl,sizeof(curl));
            if(holding && !ours){
                saved.node=parent;std::memcpy(saved.previous,rotation,sizeof(curl));
                std::memcpy(rotation,curl,sizeof(curl));changed=true;
            }else if(!holding && ours){
                std::memcpy(rotation,saved.previous,sizeof(curl));changed=true;
            }
        }
    }
    if(changed){
        struct UpdateData { float time{}; unsigned char options[8]{}; };
        using Update=void(__thiscall*)(world::Ptr,const UpdateData&,unsigned);
        static const UpdateData update{};
        world::field<Update>(world::ptr(wrist,0),0xa4)(wrist,update,0);
    }
    if(!holding)fit={};
}
bool compile(){
    for(int h=0;h<2;++h)for(int t=0;t<3;++t)for(int show=0;show<2;++show){
        char src[180];
        std::snprintf(src,sizeof(src),"begin Function {}\n SetFunctionValue (AttachModel player %d \"Bip01 %c Hand|FieldLights\\Hand%c%s.nif\")\nend",
                      show?3:2,h?'R':'L',h?'R':'L',t==2?"Cap":t?"Torch":"Flare");
        scripts[h][t][show]=game::api->compile(src);
        if(!scripts[h][t][show])return false;
    }
    for(int h=0;h<2;++h)for(int show=0;show<2;++show){
        char src[212];
        std::snprintf(src,sizeof(src),"begin Function {}\n SetFunctionValue (AttachModel player %d \"FLBody%cFlare|*%c*FieldLights\\FlareFire.nif\")\nend",
                      show?3:2,h?'R':'L',h?'R':'L');
        fireScripts[h][show]=game::api->compile(src);
        if(!fireScripts[h][show])return false;
    }
    return true;
}
bool attach(int hand,bool torch,bool show){
    Value r{};
    auto fn=scripts[hand][int(torch)][int(show)];
    return fn && game::api->call(fn,nullptr,nullptr,&r,0) && r.type==1 && r.number!=0;
}
bool cap(int hand,bool show){
    Value r{};
    auto fn=scripts[hand][2][int(show)];
    return fn && game::api->call(fn,nullptr,nullptr,&r,0) && r.type==1 && r.number!=0;
}
bool fire(int hand,bool show){
    Value r{};
    return game::api->call(fireScripts[hand][int(show)],nullptr,nullptr,&r,0) && r.type==1 && r.number!=0;
}
void clear(){for(int h=0;h<2;++h){fire(h,false);cap(h,false);for(int t=0;t<2;++t)attach(h,t,false);}}
void hide(world::Ptr n,bool hidden){
    if(n) n[0x30]=(n[0x30]&~1u)|unsigned(hidden);
}
void visuals(world::Ptr model,bool torch,bool on,float capLift,bool spent,float beamScale){
    if(torch){
        auto lens=world::named(model,"FLLens");
        hide(lens,!on);
        if(auto air=world::named(lens,"Beam air"))std::memcpy(air+0x64,&beamScale,sizeof(beamScale));
    }
    else{
        auto stopper=world::named(model,"FLCap");
        if(stopper)std::memcpy(stopper+0x5c,&capLift,sizeof(capLift)); // NiTransform local translation Y
        hide(stopper,on || spent);
        world::Children capParts(stopper);
        for(unsigned j=0;j<capParts.size();++j)hide(capParts[j],on || spent);
    }
}
world::Ptr body(world::Ptr pc,int hand,bool torch,noise::Vec controller,bool on,float capLift,bool spent,float beamScale,world::Ptr previous){
    world::Ptr chosen=nullptr;
    float closest=300.f;
    for(auto rig:{world::root(pc),world::ptr(pc,0x694)}){
        auto handNode=world::named(rig,hand?"Bip01 R Hand":"Bip01 L Hand");
        auto model=world::named(handNode,names[hand][int(torch)]);
        if(!model)continue;
        visuals(model,torch,on,capLift,spent,beamScale);
        auto pose=world::field<world::Pose>(model,0x68);
        auto distance=(pose.pos-controller).length();
        if(!(pose.scale>.01f && pose.scale<10.f) || distance>=55.f)continue;
        // The two animated rigs can cross at the wrist. Keep the mounted
        // rig unless the other is appreciably closer to the actual controller.
        float score=distance-(model==previous?10.f:0.f);
        if(score<closest){closest=score;chosen=model;}
    }
    return chosen;
}
}
