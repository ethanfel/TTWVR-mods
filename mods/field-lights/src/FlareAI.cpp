// SPDX-License-Identifier: GPL-3.0-only
#include "FlareAI.h"
#include "Actions.h"
#include "ThrowMotion.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <string>
#include <unordered_set>
#include <vector>
namespace flareai {
using namespace world;
using game::Action;
using game::call;
using Clock = unsigned long long;
namespace {
unsigned mod;
int darkLimit;
Effects effects;
bool available;
Ptr form(unsigned i){return lookup(mod|i);}
double numeric(const Value& v){return v.type==1?v.number:0;}
Ptr object(const Value& v){return v.type==2?v.object:nullptr;}
Action role{"role",R"(ref who
ref races
ref patrol
ref common
begin Function {who races patrol common}
 if eval who.GetPlayerTeammate || who.GetDead || !(who.IsRaceInList races)
  return
 endif
 if who.GetInFactionList patrol
  SetFunctionValue 20
 elseif who.GetInFactionList common
  SetFunctionValue 10
 endif
end)"};
Action seedStock{"seedStock",R"(ref who
ref item
int chance
int bonus
int n
begin Function {who item chance bonus}
 if eval !(who.AuxVarGetFlt "_FLR3Rolled")
  who.AuxVarSetFlt "_FLR3Rolled" 1
  if eval (GetRandomPercent < chance)
   let n := 1
   if eval (GetRandomPercent < bonus)
    let n += 1
   endif
   who.AddItem item n 1
  endif
 endif
end)"};
Action resetStock{"resetStock",R"(ref who
ref flResetObject
begin Function {who flResetObject}
 if eval !who
  return
 endif
 if eval (who.AuxVarGetFlt "_FLR3Rolled")
  who.AuxVarErase "_FLR3Rolled"
  who.AuxVarErase "_FLR3Used"
 endif
end)"};
Action listen{"listen",R"(ref callback
begin Function {callback}
 SetEventHandler "OnReset" callback
end)"};
Action inventory{"inventory","ref who\nref item\nbegin Function {who item}\n SetFunctionValue (who.GetItemCount item)\nend"};
Action encounter{"encounter",R"(ref who
int operation
begin Function {who operation}
 if operation == 1
  who.AuxVarSetFlt "_FLR3Used" 1
 elseif operation == 2
  who.AuxVarErase "_FLR3Used"
 else
  SetFunctionValue (who.AuxVarGetFlt "_FLR3Used")
 endif
end)"};
Action hostile{"hostile","ref who\nref target\nbegin Function {who target}\n SetFunctionValue (who.GetShouldAttack target)\nend"};
Action anim{"anim",R"(ref who
begin Function {who}
 SetFunctionValue (who.PlayAnimationPath "characters\_male\1gtattackthrow6.kf" 0)
end)"};
Action trialCell{"trialCell","begin Function {}\n SetFunctionValue JuryStStation02\nend"};
Action trialTravel{"trialTravel","begin Function {}\n Console \"coc JuryStStation02\"\nend"};
Action trialSetup{"trialSetup",R"(ref item
ref raider
ref old
begin Function {item}
 if eval (player.GetParentCell) != JuryStStation02
  return
 endif
 let old := player.AuxVarGetRef "_FLR3TrialActor"
 if eval old && !(old.GetDead) && (old.GetParentCell == player.GetParentCell)
  SetFunctionValue old
  return
 endif
 player.MoveToCell JuryStStation02 5242 7854 6401
 let raider := player.PlaceAtMe Raider2GunCM 1 220 0
 if eval raider
  raider.MoveToCell JuryStStation02 5073 7854 6401
  player.SetAngle Z 270
  raider.SetAngle Z 90
  raider.AuxVarSetFlt "_FLR3Rolled" 1
  raider.AddItem item 2 1
  player.AuxVarSetRef "_FLR3TrialActor" raider
  raider.StartCombat player
  SetFunctionValue raider
 endif
end)"};
Action trialState{"trialState",R"(int stage
begin Function {stage}
 set FLMetroTrial to stage
end)"};
struct Watch {
    unsigned actor{}, target{};
    Vec known{};
    Clock knownAt{}, idleAt{}, retryAt{}, stockAt{}, dimSince{};
    int category{}, stock{};
    bool spent{}, checked{};
};
struct Windup { unsigned actor{}, flare{}; Vec aim{}, hand{}; float elapsed{}; };
std::vector<Watch> watch;
std::vector<Windup> active;
Clock scanAt{}, boxesAt{}, trialAt{};
Ptr boxesCell;
std::unordered_set<unsigned> serviceCells;
bool subscribed;
unsigned trialActor;
Clock trialLog;
bool listed(Ptr list,Ptr entry){
    if(!list || !entry)return false;
    for(Ptr n=list+0x18;n;n=ptr(n,4))if(ptr(n,0)==entry)return true;
    return false;
}
void boxes(Ptr cell,Ptr guaranteed){
    if(!serviceCells.count(id(cell)))return;
    for(Ptr n=cell+0xac;n;n=ptr(n,4)){
        auto r=ptr(n,0), b=ptr(r,0x20);
        if(!loose(r)||r==guaranteed||field<unsigned char>(b,4)!=0x1b)continue;
        if(listed(form(0x850),b))call(seedStock,r,form(0x801),30,50);
        else if(listed(form(0x851),b))call(seedStock,r,form(0x801),10,0);
    }
}
bool canAct(Ptr r){
    return field<unsigned char>(r,4)==0x3b && r!=player() && !field<unsigned char>(r,0x18d)
        && !field<unsigned>(r,0x108) && !(field<unsigned>(r,8)&0x820) && root(r);
}
Ptr handNode(Ptr actor){return named(root(actor),"Bip01 R Hand");}
bool handPosition(Ptr actor,Vec& out){
    auto node=handNode(actor);
    if(!node)return false;
    out=field<Vec>(node,0x8c);
    return out.valid() && (out-field<Vec>(actor,0x30)).length()<170;
}
// The stock throw animation provides the same release key used by Field Weapons.
bool releaseKey(Ptr actor){
    Ptr manager=ptr(ptr(ptr(actor,0x68),0x1c0),0xd8),sequences=ptr(manager,0x38);
    const auto count=field<unsigned short>(manager,0x3e);
    for(unsigned i=0;sequences && i<count && count<=field<unsigned short>(manager,0x3c);++i){
        Ptr seq=ptr(sequences,4*i);
        auto state=field<unsigned>(seq,0x44); const char* path=field<const char*>(seq,8);
        if(!path || (state!=1 && state!=2 && state!=5))continue;
        auto filename=std::strrchr(path,'\\');
        if(_stricmp(filename?filename+1:path,"1gtattackthrow6.kf"))continue;
        auto text=ptr(seq,0x20),keys=ptr(text,0x10); auto n=field<unsigned>(text,0xc);
        for(unsigned k=0;keys && k<n;++k){
            auto label=field<const char*>(keys,k*8+4);
            if(label && !_stricmp(label,"release"))return field<float>(seq,0x3c)>=field<float>(keys,k*8);
        }
    }
    return false;
}
void advance(Ptr cell){
    if(active.empty())return;
    // Fallout's BSTimer::fDelta advances with simulation. A stalled renderer
    // can consume seconds of wall time without advancing the throw animation.
    const auto timer=reinterpret_cast<Ptr>(0x11f6394);
    const float elapsed=std::clamp(field<float>(timer,0x0c),0.f,.125f);
    for(auto it=active.begin();it!=active.end();){
        auto& w=*it;auto a=lookup(w.actor);
        bool holding=canAct(a) && samePlaySpace(cell,ptr(a,0x40)) && handPosition(a,w.hand);
        bool release=holding && releaseKey(a);
        if(holding)effects.carry(w.flare,w.hand);
        w.elapsed+=elapsed;
        if(holding && !release && w.elapsed<2.1f){++it;continue;}
        Vec velocity{};
        if(release){
            Vec delta=(w.aim-w.hand)*(1.f/clutter::gameUnitsPerMetre);
            const float flight=std::clamp(std::hypot(delta.x,delta.y)/6.f,.32f,1.1f);
            velocity=delta*(1.f/flight);velocity.z+=4.905f*flight;
        }
        effects.drop(w.flare,velocity);
        effects.report(release?"throw":"drop",a,w.flare,0);
        it=active.erase(it);
    }
}
bool usefulAim(Ptr actor,Vec point){
    Vec delta=point-field<Vec>(actor,0x30);
    auto reach=std::hypot(delta.x,delta.y);
    return point.valid() && reach>=60 && reach<=900 && std::abs(delta.z)<175;
}
void consider(Ptr actor,Ptr pc,Clock now,bool rt){
    auto idActor=id(actor);
    auto it=std::find_if(watch.begin(),watch.end(),[=](const Watch& w){return w.actor==idActor;});
    if(it==watch.end()){watch.push_back({idActor});it=watch.end()-1;}
    auto& w=*it;
    if(now>=w.stockAt){
        w.category=int(numeric(call(role,actor,form(0x855),form(0x853),form(0x854))));
        if(w.category){
            call(seedStock,actor,form(0x801),w.category,w.category==20?20:0);
            w.stock=int(numeric(call(inventory,actor,form(0x801))));
        }
        w.stockAt=now+2800;
    }
    if(!w.category || !rt)return;
    if(!w.checked){w.spent=numeric(call(encounter,actor,0));w.checked=true;}
    auto process=ptr(actor,0x68);
    bool combat=field<unsigned char>(actor,0x104)!=0;
    auto target=combat?ptr(actor,0x128):nullptr;
    if(!target && w.knownAt && now-w.knownAt<=12000)target=lookup(w.target);
    if(!target)target=pc;
    auto type=field<unsigned char>(target,4);
    if((type!=0x3b && type!=0x3c) || field<unsigned>(target,0x108) || !samePlaySpace(ptr(actor,0x40),ptr(target,0x40)))return;
    if(w.target!=id(target)){w.knownAt=0;w.dimSince=0;w.target=id(target);}
    using Query=Ptr(__thiscall*)(Ptr,Ptr,unsigned);
    auto det=field<Query>(ptr(process,0),0x504)(process,target,0);
    auto level=field<unsigned char>(det,4);
    bool sees=det && field<unsigned char>(det,0x1e) && field<int>(det,8)>=0;
    bool recentLoss=w.knownAt && now-w.knownAt<=12000 && !sees;
    bool reacting=combat || recentLoss || (level>0 && numeric(call(hostile,actor,target)));
    if(idActor==trialActor && now>=trialLog){
        trialLog=now+2000;
        effects.report(sees?"trial_seen":(reacting?"trial_search":"trial_idle"),actor,unsigned(std::max(w.stock,0)),field<float>(process,0x3c4));
    }
    if(!reacting){
        w.dimSince=0;
        if(!w.idleAt)w.idleAt=now;
        if(now-w.idleAt>=6000){if(w.spent)call(encounter,actor,2);w.spent=false;w.knownAt=0;}
        return;
    }
    w.idleAt=0;
    if(w.stock<1 || w.spent){w.dimSince=0;return;}
    const float light=field<float>(process,0x3c4);
    const bool dark=std::isfinite(light) && light>=0 && light<=darkLimit;
    float targetLight=0;
    if(sees){
        w.known=field<Vec>(target,0x30);w.knownAt=now;
        // Combat AI can retain a visible target in near darkness. Give it time
        // to identify the target before it spends a flare for illumination.
        auto targetProcess=ptr(target,0x68);
        if(!combat || !dark || !targetProcess || field<unsigned char>(targetProcess,0x28)){
            w.dimSince=0;
            return;
        }
        targetLight=field<float>(targetProcess,0x3c4);
        if(!std::isfinite(targetLight) || targetLight<0 || targetLight>darkLimit){
            w.dimSince=0;
            return;
        }
        if(!w.dimSince)w.dimSince=now;
        if(now-w.dimSince<2200)return;
    }else w.dimSince=0;
    // Without a sighting, accept only an alerted actor's native perceived location.
    // Never read the position of an unseen target.
    if(!w.knownAt || now-w.knownAt>12000){
        if(!det || !level)return;
        auto heard=field<Vec>(det,0x0c);
        if(!usefulAim(actor,heard))return;
        w.known=heard;w.knownAt=now;
    }
    if(now<w.retryAt || !dark ||
       !usefulAim(actor,w.known) || effects.covered(ptr(actor,0x40),w.known))return;
    for(const auto& pending:active)if((pending.aim-w.known).length()<500)return;
    Vec hand{};
    w.retryAt=now+1500;
    if(!handPosition(actor,hand)||!numeric(call(anim,actor)))return;
    unsigned flare=effects.ignite(actor,hand);
    if(!flare)return;
    --w.stock;w.spent=true;call(encounter,actor,1);
    if(sees)effects.report("dim_visible_target",actor,id(target),targetLight);
    active.push_back({idActor,flare,w.known,hand,0.f});effects.report("ignite",actor,flare,light);
}
}
bool init(unsigned prefix,int maxLight,Effects impl){
    mod=prefix;darkLimit=maxLight;effects=impl;
    std::ifstream file("Data/NVSE/Plugins/TTWVRFieldLights/supply-cells.txt");
    std::string line, previousMaster;
    unsigned index=255;
    while(std::getline(file,line)){
        auto bar=line.find('|');
        if(bar==std::string::npos)continue;
        auto master=line.substr(0,bar);
        if(previousMaster!=master){
            previousMaster=master;
            std::string script="begin Function {}\n SetFunctionValue (GetModIndex \""+master+"\")\nend";
            Action resolve{"resolve",script.c_str()};
            resolve.compiled=game::api->compile(resolve.source);
            index=resolve.compiled?unsigned(numeric(call(resolve))):255;
        }
        unsigned local=0;
        if(index<255 && std::sscanf(line.c_str()+bar+1,"%x",&local)==1 && local<=0xffffff)
            serviceCells.insert((index<<24)|local);
    }
    bool ok=true;
    for(auto a:{&role,&seedStock,&resetStock,&listen,&inventory,&encounter,&hostile,&anim,&trialCell,&trialTravel,&trialSetup,&trialState}){
        a->compiled=game::api->compile(a->source);
        if(!a->compiled){effects.report(a->name,nullptr,0,0);ok=false;}
    }
    available=ok && !serviceCells.empty();return available;
}
void reset(){watch.clear();active.clear();boxesCell=nullptr;scanAt=boxesAt=trialAt=0;subscribed=false;trialActor=0;trialLog=0;}
void update(Ptr pc,Clock now,bool rt,Ptr guaranteed){
    if(!available)return;
    Ptr cell=ptr(pc,0x40);
    if(!subscribed){call(listen,resetStock.compiled);subscribed=true;}
    advance(cell);
    if(now<scanAt)return;
    scanAt=now+330;
    auto trial=int(field<float>(form(0x856),0x24));
    if(trial==1){call(trialState,2);call(trialTravel);trialAt=now+1200;return;}
    if(trial==2 && now>=trialAt && cell==object(call(trialCell))){
        auto raider=object(call(trialSetup,form(0x801)));
        call(trialState,0);
        trialActor=id(raider);effects.report("metro_trial",raider,0,0);
    }
    if(cell!=boxesCell || now>=boxesAt){
        boxes(cell,guaranteed);
        if(!(field<unsigned char>(cell,0x24)&1)){
            Ptr seen[9]{cell};unsigned count=1;
            for(float x:{-220.f,0.f,220.f})for(float y:{-220.f,0.f,220.f}){
                auto near=cellAt(cell,field<Vec>(pc,0x30)+Vec{x,y,0});
                if(near && std::find(seen,seen+count,near)==seen+count){seen[count++]=near;boxes(near,guaranteed);}
            }
        }
        boxesCell=cell;boxesAt=now+4000;
    }
    auto manager=reinterpret_cast<Ptr>(0x11e0e80);
    auto data=ptr(manager,8);unsigned begin=field<unsigned>(manager,0x14),end=field<unsigned>(manager,0x24);
    if(!data || end>field<unsigned short>(manager,0xc))return;
    for(unsigned j=begin;j<end;++j){
        auto actor=ptr(data,4*j),process=ptr(actor,0x68);
        if(canAct(actor) && process && !field<unsigned char>(process,0x28) && samePlaySpace(cell,ptr(actor,0x40)) &&
           (field<Vec>(actor,0x30)-field<Vec>(pc,0x30)).length()<2200)consider(actor,pc,now,rt);
    }
    watch.erase(std::remove_if(watch.begin(),watch.end(),[=](const Watch& w){
        auto a=lookup(w.actor);
        return !canAct(a) || !samePlaySpace(cell,ptr(a,0x40)) || (field<Vec>(a,0x30)-field<Vec>(pc,0x30)).length()>2400;
    }),watch.end());
}
}
