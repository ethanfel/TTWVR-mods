// Isolated game test using the raider's actual thrown reference in Save 113.
bool testRetiredTorches(unsigned flareRef){
    auto pc=world::player(),cell=world::ptr(pc,0x40);
    auto pos=world::field<Point>(pc,0x30);
    auto place=[&](unsigned type){
        return asForm(call(light,form(type),cell,nullptr,fixed(pos.x),fixed(pos.y),fixed(pos.z+5)));
    };
    auto loose=place(Torch),held=place(Torch),beamLamp=place(0x820),spill=place(0x823);
    if(!loose || !held || !beamLamp || !spill)return false;
    const unsigned heldID=world::id(held),beamID=world::id(beamLamp),spillID=world::id(spill);
    call(registry,loose);call(registry,held);
    call(state,loose,1,12345,67890);call(state,held,3,54321,87654);
    call(lampWrite,loose,0,beamLamp);call(lampWrite,held,3,spill);
    int before=int(number(call(stock,form(Torch))));
    auto tokenStock=[&](){return int(number(call(stock,form(0x808))));};
    call(slots,form(0x808),form(Torch));
    restore();updateStock();restore();
    auto flare=existing(flareRef);
    bool retired=number(call(readState,loose,0))==0 && number(call(readState,loose,1))==12345
        && !world::loose(world::lookup(heldID)) && !world::loose(world::lookup(beamID)) && !world::loose(world::lookup(spillID));
    bool disabled=!usable(loose) && !drawItem(0,pos) && binding[0]<0 && !tokenStock()
        && number(call(stock,form(Torch)))==before+1;
    log("ground_test torch_upgrade retired=%d disabled=%d flare_lit=%d",retired,disabled,flare && flare->on);
    return retired && disabled && flare && flare->on;
}
void testSettledFlare(){
    static int pass=0,initialStock=0;
    static unsigned ref;
    static ULONGLONG next;
    auto now=GetTickCount64();
    if(pass>=3 || !previous || now<next)return;
    auto pc=world::player(),cell=world::ptr(pc,0x40);
    if(world::id(cell)!=0x06016da7)return;
    Item* item=existing(ref);
    if(!item){
        for(auto& i:items)if(i.releasedAt && now-i.releasedAt>4300 && i.on){item=&i;ref=i.ref;break;}
        if(!item)return;
    }
    auto obj=world::lookup(ref);
    auto root=world::root(obj);
    auto body=world::mobileBody(root);
    auto tip=world::named(root,"LampOrigin");
    if(!body || !tip || !world::field<unsigned short>(body,0xb0))return;
    auto pose=world::field<world::Pose>(tip,0x68);
    auto tube=pose.pos-Point{pose.rot[0][1],pose.rot[1][1],pose.rot[2][1]}*(7.f*pose.scale);
    if(!pass){
        auto base=world::ptr(obj,0x20);
        // TESObjectLIGH::fullName (the displayed name), independent of the editor ID.
        auto name=world::field<const char*>(base,0x34);
        log("ground_test landed ref=%08x name=%s carry=%u script=%08x",ref,name?name:"(null)",(world::field<unsigned>(base,0xa8)>>1)&1,world::id(world::ptr(base,0x7c)));
        initialStock=int(number(call(stock,form(Flare))));
        auto activate=api->compile("ref item\nbegin Function {item}\n item.Activate player 1\nend");
        if(!name || std::strcmp(name,"R-3 Road Flare") || !activate){log("ground_test FAIL name/activation");pass=3;return;}
        Value v{};api->call(activate,nullptr,nullptr,&v,1,obj);
    }
    if(!world::loose(obj) || number(call(stock,form(PhysicalFlare))) || int(number(call(stock,form(Flare))))!=initialStock){
        log("ground_test FAIL inventory");pass=3;return;
    }
    if(pass==2 && !testRetiredTorches(ref)){log("ground_test FAIL torch upgrade");pass=3;return;}
    if(pass==2){log("ground_test PASS both rethrows landed; ref=%08x sealed=%d",ref,initialStock);++pass;return;}
    int hand=pass;
    input::Hand samples[2]{};
    auto& raw=samples[hand];raw.tracked=true;raw.pos=tube+Point{10,0,42};
    applyHandInput(pc,now-110,samples,false);
    float nearest;
    if(nearbyFlare(raw.pos,cell,true,false,obj,samples,nearest)!=item){
        log("ground_test FAIL aimed settled reach distance=%.2f",nearest);pass=3;return;
    }
    raw.grip=true;
    applyHandInput(pc,now-100,samples,false);
    if(hands[hand].manual!=ref){log("ground_test FAIL ground grab hand=%d",hand);pass=3;return;}
    auto rig=world::root(pc);
    auto wrist=world::named(rig,hand?"Bip01 R Hand":"Bip01 L Hand");
    raw.pos=world::field<Point>(wrist,0x8c);
    applyHandInput(pc,now-80,samples,false);
    auto first=world::named(wrist,hand?"Bip01 R Finger11":"Bip01 L Finger11");
    if(!first || !item->havePose){log("ground_test FAIL hand attachment %d",hand);pass=3;return;}
    float before[9];std::memcpy(before,first+0x34,sizeof(before));
    playerGrip(true);
    bool curled=std::memcmp(before,first+0x34,sizeof(before))!=0;
    playerGrip(false);
    bool restored=!std::memcmp(before,first+0x34,sizeof(before));
    if(!curled || !restored){log("ground_test FAIL pose %d %d",curled,restored);pass=3;return;}
    hands[hand].movement={};
    for(int j=0;j<=6;++j){
        raw.pos.x+=(hand?-1.f:1.f)*2;
        applyHandInput(pc,now-65+j*10,samples,false);
    }
    raw.grip=false;
    applyHandInput(pc,now,samples,false);
    body=world::mobileBody(world::root(obj));
    float speed=world::field<Point>(body,0x1b0).length();
    log("ground_test hand=%d ref=%08x curled=%d restored=%d release_speed=%.2f remaining=%.1f",hand,ref,curled,restored,speed,item->charge);
    if(hands[hand].manual || !item->on || !body || speed<5){log("ground_test FAIL release");pass=3;return;}
    ++pass;next=now+2500;
}
