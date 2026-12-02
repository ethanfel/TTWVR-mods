// Compiled exclusively into the isolated runtime test DLL.
bool testAlternateFlare(Ptr pc,ULONGLONG now){
    // Exercise the optional bank callback in the game, even with a stock TTWVR install.
    auto previousBank=bankForm;
    bankForm=[](int hand,int slot){return hand==1 && slot==6 ? int(prefix|0x809u) : 0;};
    input::connectBank(bankForm,prefix|0x809u);
    updateStock();
    input::Hand sample[2]{};
    auto& palm=sample[1];
    palm.tracked=true;palm.pos=world::field<Point>(pc,0x30)+Point{18,22,65};
    palm.slot=6;
    int before=int(number(call(stock,form(Flare))));
    applyHandInput(pc,now-2,sample,false);
    palm.grip=true;applyHandInput(pc,now-1,sample,false);
    bool drawn=hands[1].manual && hands[1].originSlot==6 && number(call(stock,form(Flare)))==before-1;
    palm.grip=false;applyHandInput(pc,now,sample,false);
    bool stowed=!hands[1].manual && number(call(stock,form(Flare)))==before;
    bankForm=previousBank;input::connectBank(bankForm,prefix|0x809u);
    resetHands();updateStock();
    log("smoke alternate_flare drawn=%d stowed=%d",drawn,stowed);
    return drawn && stowed;
}
void smoke(){
    static int phase=GetPrivateProfileIntA("Testing","Door",0,ini)?30:(GetPrivateProfileIntA("Testing","BeamOnly",0,ini)?11:0);static unsigned ids[2], savedGeneration;static ULONGLONG after;
    auto now=GetTickCount64();
    auto pc=world::player();
    if(!input::rtReady()||restorePending||!previous||now<after||phase==9)return;
    after=now+500;
    static unsigned throwID;static Point releaseOrigin;static int flareStock;
    static int warmup; if(warmup++<5){log("smoke warmup=%d",warmup);return;}
    if(phase!=5)log("smoke phase=%d",phase);
    if(phase==0){
        auto left=input::read(0),right=input::read(1);
        unsigned age,bits,validity,poses;
        input::testInputStatus(age,bits,validity,poses);
        log("smoke controllers left=%d right=%d sample_age=%u buttons=%x pose_flags=%x world_poses=%x",left.tracked,right.tracked,age,bits,validity,poses);
        if(!left.tracked || !right.tracked){
            static auto deadline=now+15000;
            if(now>=deadline){log("smoke FAIL simulated controllers");phase=9;}
            return;
        }
        if(!testAlternateFlare(pc,now)){log("smoke FAIL alternate holster");phase=9;return;}
        auto p=world::field<Point>(pc,0x30)+Point{0,20,65};
        for(unsigned k=0;k<2;++k){
            auto item=drawItem(k,p+Point{15.f*k,0,0});
            ids[k]=world::id(item);
            if(!track(item)){log("smoke FAIL phase=draw kind=%u ref=%08x",k,ids[k]);phase=9;return;}
        }
        grip::attach(0,true,true);grip::attach(1,false,true);
        log("smoke drew torch=%08x flare=%08x",ids[0],ids[1]);++phase;return;
    }
    auto t=existing(ids[0]),f=existing(ids[1]);auto torch=world::lookup(ids[0]),flare=world::lookup(ids[1]);
    if(phase==1 && t && f){
        auto pos=world::field<Point>(pc,0x30)+Point{0,24,60};
        auto handPoint=[&](const char* name){
            for(auto rig:{world::root(pc),world::ptr(pc,0x694)})
                if(auto node=world::named(rig,name))return world::field<world::Pose>(node,0x68).pos;
            return pos;
        };
        auto left=grip::body(pc,0,true,handPoint("FLBodyLTorch"),true);
        auto right=grip::body(pc,1,false,handPoint("FLBodyRFlare"),false);
        auto cap=world::named(right,"FLCap");
        auto fireCount=[](Ptr body){
            unsigned count=0;world::Children children(body);
            for(unsigned j=0;j<children.size();++j){
                auto name=world::field<const char*>(children[j],8);
                if(name && !std::strncmp(name,"FLFuseEffect",12))++count;
            }
            return count;
        };
        bool cold=right && cap && !(cap[0x30]&1) && !fireCount(right) && !world::named(world::root(flare),"FLFire");
        grip::fire(1,true);
        bool burning=fireCount(right)==1;
        grip::fire(1,false);
        bool handsOK=left && cold && burning && !fireCount(right);
        log("smoke grips cold=%d hand_flame=%d removed=%d",cold,burning,!fireCount(right));
        grip::clear();
        if(!handsOK || grip::body(pc,0,true,pos,false) || grip::body(pc,1,false,pos,false)){
            log("smoke FAIL native grips");phase=9;return;
        }
        log("smoke prepose");
        call(pose,torch,fixed(pos.x),fixed(pos.y),fixed(pos.z),fixed(90),0,0,1);
        log("smoke postpose");
        log("smoke nodes torch=%d flare=%d",!!world::named(world::root(torch),"LampOrigin"),!!world::named(world::root(flare),"LampOrigin"));
        operate(*t,torch,false);
        auto marker=world::named(world::root(flare),"LampOrigin");
        if(!marker){log("smoke FAIL flare tip");phase=9;return;}
        auto tip=world::field<world::Pose>(marker,0x68);
        Point axis{tip.rot[0][1],tip.rot[1][1],tip.rot[2][1]};
        for(int carrier=0;carrier<2;++carrier){
            int other=1-carrier;
            input::Hand sample[2]{};
            sample[carrier].tracked=sample[other].tracked=true;
            sample[carrier].held=flare;sample[carrier].grip=true;
            sample[other].pos=tip.pos;sample[other].trigger=true;
            hands[other].valid=true;
            updateCaps(sample,false);
            sample[other].grip=true;updateCaps(sample,false);
            hands[other].grip=true;
            sample[other].pos=tip.pos-axis*3.f;updateCaps(sample,false);
            if(f->on){log("smoke FAIL premature ignition");phase=9;return;}
            sample[other].pos=tip.pos+axis*5.f;updateCaps(sample,false);
            if(!f->on || !hands[other].looseCap){log("smoke FAIL cap pull carrier=%d",carrier);phase=9;return;}
            sample[other].grip=false;updateCaps(sample,false);hands[other]={};
            if(carrier==0)f->on=false;
        }
        log("smoke cap pull both hands passed");
        grip::attach(1,false,true);
        input::Hand carrier{};carrier.tracked=carrier.grip=true;
        carrier.pos=handPoint("FLBodyRFlare");
        followHand(*f,flare,pc,1,carrier,now);
        positionLight(*f,flare,world::ptr(pc,0x40),now);
        if(!f->handFire || !f->havePose || !f->lightId){log("smoke FAIL first held ignition");phase=9;return;}
        phase=17;after=now+80;return;
    }
    if(phase==17 && f){
        auto lamp=nativePoint(world::root(world::lookup(f->lightId)));
        auto axis=Point{f->lensPose.rot[0][1],f->lensPose.rot[1][1],f->lensPose.rot[2][1]};
        auto delta=world::field<world::Pose>(lamp,0x68).pos-f->lensPose.pos;
        float along=beam::dot(axis,delta)/f->lensPose.scale;
        log("smoke held ignition native_light=%d offset_from_fuse=%.2f",!!lamp,along);
        if(!lamp || along<6.f || along>7.f){log("smoke FAIL ignition light position");phase=9;return;}
        thaw(*f);phase=2;return;
    }
    if(phase==2 && f && t){
        log("smoke emitters torch=%08x flare=%08x remaining=%.3f player=%.2f",t->lightId,f->lightId,f->charge,number(call(measure,0)));
        int spill=0;
        for(unsigned j=1;j<5;++j)spill+=t->lampId(j)!=0 && world::id(asForm(call(lampRead,torch,j)))==t->lampId(j);
        auto point=nativePoint(world::root(world::lookup(t->lightId)));
        float radius=world::field<float>(point,0xe0);
        log("smoke beam spill=%d core_radius=%.2f",spill,radius);
        if(spill<1 || spill>2 || !t->lampId(2) || !world::named(world::root(flare),"FLFuseEffect") || !point || radius<=0 || radius>285 || !t->lightId || !f->lightId){log("smoke FAIL phase=emitters");phase=9;return;}
        t->charge=14.f;t->wear=90.f;storeState(*t);
        f->charge=1.6f;storeState(*f);
        restore();
        ++phase;return;
    }
    if(phase==3 && t && f){
        auto charge=t->charge;
        bool valid=f->on && charge>10 && charge<=14 && t->wear>85 && t->wear<=90;
        operate(*t,torch,false);
        int stockBefore=int(number(call(stock,form(Torch))));
        hands[0].manual=t->ref;releaseHand(0,*t,torch,-1,now);
        double stowed=int(number(call(stock,form(Torch))))-stockBefore;
        auto p=world::field<Point>(pc,0x30)+Point{0,25,70};
        auto obj=drawItem(0,p);
        auto back=track(obj);
        log("smoke restore=%d stowed=%.0f redrawn_charge=%.3f",valid,stowed,back?back->charge:-1.);
        if(!valid||stowed!=1||!back||std::abs(back->charge-charge)>.01){log("smoke FAIL phase=stow");phase=9;return;}
        ids[0]=world::id(obj);
        after=now+2500;++phase;return;
    }
    if(phase==4){
        if(kind(flare)!=Spent || f || !t){log("smoke FAIL burnout");phase=9;return;}
        auto pos=world::field<Point>(pc,0x30)+Point{0,24,45};
        auto obj=drawItem(1,pos);
        auto fresh=track(obj);
        if(!fresh){log("smoke FAIL disk setup");phase=9;return;}
        ids[1]=world::id(obj);operate(*fresh,obj,false);
        fresh->charge=65;storeState(*fresh);
        ids[1]=world::id(obj);
        auto start=world::field<Point>(pc,0x30)+Point{22.f,27.f,83.f};
        auto missile=drawItem(1,start);
        auto moving=track(missile);
        if(!moving || kind(missile)!=PhysicalFlare){log("smoke FAIL physical flare setup");phase=9;return;}
        throwID=moving->ref;operate(*moving,missile,false);
        flareStock=int(number(call(stock,form(Flare))));
        phase=20;return;
    }
    if(phase==20 || phase==22){
        auto obj=world::lookup(throwID);auto item=existing(throwID);auto root=world::root(obj);
        if(!item || !root || !item->on || world::field<unsigned char>(world::ptr(obj,0x20),4)!=0x1e){
            log("smoke FAIL physical form");phase=9;return;
        }
        if(phase==20){
            auto host=controller::host();
            if(!host){log("smoke FAIL unknown TTWVR host");phase=9;return;}
            const bool v120=std::strcmp(host.layout->version,"1.2")==0;
            const bool v119=std::strcmp(host.layout->version,"1.1.9")==0;
            using Supported=bool(__cdecl*)(unsigned);
            auto accepts=reinterpret_cast<Supported>(host.base+(v120?0x1ea110:v119?0x1cd0f0:0x1cb810));
            bool magnetic=accepts(world::field<unsigned char>(world::ptr(obj,0x20),4));
            bool old=accepts(world::field<unsigned char>(form(OldPhysicalFlare),4));
            bool mobile=world::mobileBody(root)!=nullptr;
            using Mass=float(__cdecl*)(Ptr);
            float mass=reinterpret_cast<Mass>(host.base+(v120?0x1edea0:v119?0x1cf7b0:0x1cded0))(root);
            log("smoke native_glove eligible=%d legacy=%d mobile=%d mass=%.2f",magnetic,old,mobile,mass);
            if(!magnetic || old || !mobile || !(mass>0.f && mass<=1.f)){log("smoke FAIL native glove eligibility");phase=9;return;}
        }
        auto poseNow=world::field<world::Pose>(root,0x68);
        int hand=phase==20?0:1;
        auto marker=world::named(root,"LampOrigin");
        if(!marker){log("smoke FAIL rendered flare tube missing");phase=9;return;}
        auto tip=world::field<world::Pose>(marker,0x68);
        Point axis{tip.rot[0][1],tip.rot[1][1],tip.rot[2][1]};
        auto tube=tip.pos-axis*(7.f*tip.scale);
        input::Hand sample[2]{};auto& palm=sample[hand];
        palm.tracked=true;palm.pos=tube+Point{0,0,130};
        applyHandInput(pc,now-3,sample,false);
        if(phase==20){
            // Squeeze outside the tube, then make contact with the grip held.
            palm.grip=true;applyHandInput(pc,now-2,sample,false);
            if(hands[hand].manual){log("smoke FAIL flare grabbed out of reach");phase=9;return;}
            palm.pos=tube+Point{0,0,10};palm.pulling=obj;
            applyHandInput(pc,now-1,sample,false);
            if(hands[hand].manual){log("smoke FAIL intercepted glove pull");phase=9;return;}
            palm.pulling=nullptr;
        }else palm.pos=tube+Point{0,0,37}; // reach down with the opposite hand
        palm.grip=true;
        double before=item->charge;
        applyHandInput(pc,now-1,sample,false);
        if(hands[hand].manual!=throwID || item->hand!=hand || item->charge!=before){
            log("smoke FAIL regrip via input hand=%d got=%08x wanted=%08x",hand,hands[hand].manual,throwID);
            phase=9;return;
        }
        log("smoke regrip_input hand=%d method=%s timer=%.2f",hand,phase==20?"held_on_approach":"reach_down",item->charge);
        call(park,obj);
        item->heldPose=poseNow;item->heldPose.pos=world::field<Point>(pc,0x30)+Point{22.f,27.f,83.f};
        item->havePose=true;releaseOrigin=item->heldPose.pos;
        float sign=hand?-1.f:1.f;
        hands[hand].movement={};
        for(int j=0;j<=6;++j)
            hands[hand].movement.sample({sign*3.f*j,0,0},now*.001-.060+j*.010);
        // Release directly over a bound flare holster, where a capped flare would stow.
        int previousBinding=binding[1];binding[1]=3;
        palm.grip=false;palm.slot=3;
        palm.pos=world::field<Point>(pc,0x30)+Point{sign*18.f,0,0};
        applyHandInput(pc,now,sample,false);
        binding[1]=previousBinding;
        auto v=world::field<Point>(world::mobileBody(world::root(obj)),0x1b0);
        if(v.x*sign<20.f){log("smoke FAIL throw velocity %.2f",v.x);phase=9;return;}
        ++phase;after=now+240;return;
    }
    if(phase==21 || phase==23){
        auto obj=world::lookup(throwID);auto item=existing(throwID);
        auto moved=world::field<world::Pose>(world::root(obj),0x68).pos-releaseOrigin;
        float along=moved.x*(phase==21?1.f:-1.f);
        auto activate=api->compile("ref obj\nbegin Function {obj}\n obj.Activate player 1\nend");
        Value value{};if(activate)api->call(activate,nullptr,nullptr,&value,1,obj);
        log("smoke world_throw ref=%08x pass=%d forward_m=%.2f remaining=%.2f",throwID,phase,along/70.f,item?item->charge:0.);
        if(!activate || along<10.f || !item || !item->on || kind(obj)!=PhysicalFlare ||
           number(call(stock,form(Flare)))!=flareStock || number(call(stock,form(PhysicalFlare)))!=0){
            log("smoke FAIL world throw activation=%d form=%x sealed=%.0f expected=%d physical=%.0f",!!activate,kind(obj),number(call(stock,form(Flare))),flareStock,number(call(stock,form(PhysicalFlare))));phase=9;return;
        }
        if(phase==21){phase=22;return;}
        item->charge=.01;
        savedGeneration=restoreGeneration;log("smoke WAIT_SAVE");phase=5;return;
    }
    if(phase==5 && restoreGeneration>savedGeneration){
        bool restored=t && f && f->on && t->charge>10 && t->charge<14 && f->charge>30 && f->charge<=65;
        if(restored && !f->lightId)return;
        log("smoke %s disk_reload torch_charge=%.3f flare_time=%.3f emitter=%08x",restored?"restored":"FAIL",t?t->charge:-1.,f?f->charge:-1.,f?f->lightId:0);
        if(!restored){phase=9;return;}
        log("smoke WAIT_CAVE");phase=6;return;
    }
    static Point samplePosition,flarePosition,restingFlare;
    static float maxTravel,litReading;
    static unsigned caveFlare,stableSamples;
    static float baseline;
    static unsigned samples;
    static double sum;
    if(phase==6){
        if((world::id(world::ptr(pc,0x40))&0xffffff)!=0x153159)return;
        static bool stopped;
        if(!stopped){
            auto freeze=api->compile("begin Function {}\n DisablePlayerControls 1 0 0 0 0 0 0\n player.SetRestrained 1\nend");
            if(freeze){Value value{};api->call(freeze,nullptr,nullptr,&value,0);}
            stopped=true;
        }
        auto current=world::field<Point>(pc,0x30);
        if((current-samplePosition).length()>1.f)stableSamples=0;
        samplePosition=current;
        if(++stableSamples<10)return;
        log("smoke cave_position x=%.1f y=%.1f z=%.1f", current.x,current.y,current.z);
        samples=0;sum=0;after=now+4000;phase=7;return;
    }
    if(phase==7 || phase==8){
        if(phase==8){
            auto obj=world::lookup(caveFlare);auto pos=world::field<Point>(obj,0x30);
            if(!samples)restingFlare=pos;
            maxTravel=std::max(maxTravel,(pos-restingFlare).length());
            log("smoke cave_flare xyz=%.1f,%.1f,%.1f travel=%.2f",pos.x,pos.y,pos.z,(pos-flarePosition).length());
        }
        sum+=number(call(measure,0));
        if(++samples<6)return;
        auto light=float(sum/samples);
        if(phase==7){
            baseline=light;
            auto p=samplePosition+Point{45,42,70};
            auto end=p;end.z-=160;
            double remainder=number(call(ray,fixed(p.x),fixed(p.y),fixed(p.z),fixed(end.x),fixed(end.y),fixed(end.z)));
            if(remainder<=0 || remainder>160){log("smoke FAIL cave floor (%.2f)",remainder);phase=9;return;}
            p.z=end.z+float(remainder)+5;
            flarePosition=p;
            log("smoke floor_placement x=%.2f y=%.2f z=%.2f",p.x,p.y,p.z);
            auto obj=drawItem(1,p);
            auto item=track(obj);
            if(!item){log("smoke FAIL cave flare");phase=9;return;}
            caveFlare=item->ref;
            operate(*item,obj,false);
            sum=0;samples=0;phase=15;return;
        }
        auto item=existing(caveFlare);
        float moved=(world::field<Point>(pc,0x30)-samplePosition).length();
        auto source=world::lookup(caveFlare);
        const float distance=source?(world::field<Point>(source,0x30)-samplePosition).length():-1.f;
        log("smoke cave_lit baseline=%.2f lit=%.2f player_displacement=%.2f flare_distance=%.2f flare_motion_during_sample=%.2f",baseline,light,moved,distance,maxTravel);
        if(!item || !item->on || !item->lightId || moved>5 || distance<0 || distance>=420 || maxTravel>5 || light<=baseline+1){
            log("smoke FAIL cave_lit");phase=9;return;
        }
        litReading=light;item->charge=.05;phase=10;samples=0;sum=0;after=now+4500;return;
    }
    if(phase==15){
        auto obj=world::lookup(caveFlare);
        if(!world::root(obj))return;
        // Fix the light on the test stand while measuring illumination. A live
        // flare otherwise rolls down the cave and changes the measurement.
        call(pose,obj,fixed(flarePosition.x),fixed(flarePosition.y),fixed(flarePosition.z),0,0,0,1);
        after=now+4000;phase=8;return;
    }
    if(phase==10){
        sum+=number(call(measure,0));if(++samples<6)return;
        float darkAgain=float(sum/samples);
        float moved=(world::field<Point>(pc,0x30)-samplePosition).length();
        if(moved>=5 || std::abs(baseline-darkAgain)>=5 || existing(caveFlare)){log("smoke FAIL cave_illumination");phase=9;return;}
        log("smoke cave_illumination before=%.2f lit=%.2f expired=%.2f",baseline,litReading,darkAgain);
        log("smoke PASS RT item lifecycle");phase=9;return;
    }
    static Point doorEye,doorAxis,doorFace;
    if(phase==30){
        log("smoke WAIT_DOOR");phase=31;after=now+3500;return;
    }
    if(phase==31){
        auto door=world::root(world::lookup(0x06003b39));
        auto pcpos=world::field<Point>(pc,0x30);
        static int doorWait;
        if(++doorWait>100){log("smoke FAIL doorway never loaded");phase=9;return;}
        if(!door || (pcpos-world::field<world::Pose>(door,0x68).pos).length()>240.f)return;
        bool haveEye=worldEye(pc,doorEye);
        auto center=world::bound(door).center;
        if(doorWait%8==1)log("smoke loading_door pc=%.1f,%.1f,%.1f eye=%.1f,%.1f,%.1f center=%.1f,%.1f,%.1f",pcpos.x,pcpos.y,pcpos.z,doorEye.x,doorEye.y,doorEye.z,center.x,center.y,center.z);
        if(!haveEye || !center.valid() || (pcpos-doorEye).length()>180.f || (pcpos-center).length()>230.f)return;
        // Let the teleported camera and the space partition update together.
        static int stable;if(++stable<4)return;
        // Aim from the rig at the visible middle of the door, independent of
        // the camera direction in the lab save.
        doorAxis=beam::unit(center-doorEye);
        auto hit=beam::pick(door,doorEye,doorAxis,pc,nullptr);
        log("smoke doorway ref=06003b39 eye=%.1f,%.1f,%.1f center=%.1f,%.1f,%.1f hit=%.2f",doorEye.x,doorEye.y,doorEye.z,center.x,center.y,center.z,hit.distance);
        if(!hit.mesh || hit.distance>145.f){log("smoke FAIL doorway fixture");phase=9;return;}
        doorFace=doorEye+doorAxis*hit.distance;
        if(GetPrivateProfileIntA("Testing","SpotProbe",0,ini)){
            log("smoke RT_DARK");after=now+6000;phase=GetPrivateProfileIntA("Testing","SpotProbe",0,ini)==2?49:40;return;
        }
        for(int k=0;k<2;++k){
            auto obj=drawItem(k,doorEye-doorAxis*8.f);
            if(!track(obj)){log("smoke FAIL doorway draw");phase=9;return;}
            ids[k]=world::id(obj);
        }
        log("smoke RT_DARK");after=now+6500;phase=32;return;
    }
    if(phase>=49 && phase<=61){
        static unsigned fixtureId, lampId;
        auto across=beam::unit(beam::cross(doorAxis,{0,0,1}));
        Point origin=doorFace-doorAxis*69.f+across*28.f;
        auto axis=beam::unit(doorFace-origin);
        auto spawn=[&](unsigned local){
            return asForm(call(light,form(local),world::ptr(pc,0x40),nullptr,fixed(origin.x),fixed(origin.y),fixed(origin.z)));
        };
        auto orient=[&](Ptr ref,Point forward,Point position){
            auto right=beam::unit(beam::cross(forward,{0,0,1})), up=beam::cross(right,forward);
            constexpr float deg=57.29578f;
            call(pose,ref,fixed(position.x),fixed(position.y),fixed(position.z),
                 fixed(deg*std::atan2(up.y,up.z)),fixed(deg*std::asin(-up.x)),fixed(deg*std::atan2(forward.x,right.x)),0);
        };
        switch(phase){
        case 49: log("smoke optdark");after=now+6500;break;
        case 50:{
            // Place the explicitly modelled lights on a LIGH owner as a real emitter.
            auto model=form(PhysicalFlare);
            unsigned flags=1, range=700;
            unsigned rgb=0x0000ff00;
            float fade=3.8f;
            std::memcpy(model+0xa4,&rgb,4);std::memcpy(model+0xb4,&fade,4);
            std::memcpy(model+0xa8,&flags,4);std::memcpy(model+0xa0,&range,4);
            fixtureId=world::id(spawn(PhysicalFlare));
            break;
        }
        case 51:{
            auto ref=world::lookup(fixtureId);
            orient(ref,axis,origin);
            for(const char* name:{"FLExplicitSpot","FLControlPoint"}){
                auto node=world::named(world::root(ref),name);
                if(!node){log("smoke FAIL could not load %s",name);phase=9;return;}
                // Both subclasses carry the JIP base light at the same offset.
                auto owner=form(PhysicalFlare);
                std::memcpy(node+0xe8,&owner,sizeof(owner));
                setPoint(node,700.f,3.8f);
                log("smoke optics node=%s effect=%u",name,world::field<unsigned char>(node,0x9d));
            }
            break;
        }
        case 52: log("smoke optpair");after=now+7500;break;
        case 53: call(game::remove,world::lookup(fixtureId));lampId=world::id(spawn(0x820));break;
        case 54:{
            auto lamp=nativePoint(world::root(world::lookup(lampId)));
            if(!lamp){log("smoke FAIL bare point");phase=9;return;}
            setPoint(lamp,700.f,3.8f);
            log("smoke optbare");after=now+7500;break;
        }
        case 55: fixtureId=world::id(spawn(0x810));break;
        case 56:case 58:case 60:
            orient(world::lookup(fixtureId),axis*(phase==58?-1.f:1.f),origin);
            after=now+1500;break;
        default:{
            auto node=world::named(world::root(world::lookup(fixtureId)),"FLOpticalSleeve");
            auto pose=world::field<world::Pose>(node,0x68);
            Point dir{pose.rot[0][1],pose.rot[1][1],pose.rot[2][1]};
            float alignment=beam::dot(axis,dir)*(phase==59?-1.f:1.f);
            log("smoke optics sleeve=%08x alignment=%.4f distance=%.3f",world::id(world::lookup(fixtureId)),alignment,(pose.pos-origin).length());
            if(!node || alignment<.98f || (pose.pos-origin).length()>.2f){log("smoke FAIL misaligned sleeve");phase=9;return;}
            log("smoke %s",phase==57?"optface":phase==59?"optaway":"optback");
            after=now+7500;
        }}
        ++phase;return;
    }
    if(phase==62){log("smoke PASS addon optics fixture completed");phase=9;return;}
    static unsigned probeId;
    static float probeYaw;
    if(phase==40){
        // Lab-only change to our own loaded LIGH template, before creating its reference.
        auto base=form(0x820);
        unsigned flags=0x601,radius=700;float fov=32.f;
        std::memcpy(base+0xa8,&flags,4);std::memcpy(base+0xa0,&radius,4);std::memcpy(base+0xb0,&fov,4);
        auto origin=doorFace-doorAxis*65.f;
        auto ref=asForm(call(light,base,world::ptr(pc,0x40),nullptr,fixed(origin.x),fixed(origin.y),fixed(origin.z)));
        probeId=world::id(ref);phase=41;return;
    }
    if(phase==41 || phase==43){
        auto ref=world::lookup(probeId);auto root=world::root(ref);
        if(!root){log("smoke FAIL no spotlight root");phase=9;return;}
        auto pt=world::field<Point>(ref,0x30);
        auto axis=doorAxis*(phase==41?1.f:-1.f);
        call(pose,ref,fixed(pt.x),fixed(pt.y),fixed(pt.z),
             fixed(-57.29578f*std::asin(axis.z)),0,fixed(57.29578f*std::atan2(axis.x,axis.y)),0);
        auto angles=world::field<Point>(ref,0x24);
        log("smoke spot_orientation phase=%d origin=%.2f,%.2f,%.2f yaw=%.3f pitch=%.3f",phase,pt.x,pt.y,pt.z,angles.z,angles.x);
        if(phase==41)probeYaw=angles.z;
        else if(std::cos(angles.z-probeYaw)>-.99f){log("smoke FAIL lamp did not turn around");phase=9;return;}
        ++phase;after=now+1200;return;
    }
    if(phase==42 || phase==44){
        auto root=world::root(world::lookup(probeId));
        world::Children nodes(root);
        for(unsigned k=0;k<nodes.size();++k){
            auto n=nodes[k];auto name=world::field<const char*>(n,8);
            auto m=world::field<world::Pose>(n,0x68);
            log("smoke spot_node name=%s vtable=%08x effect=%u basis_y=%.3f,%.3f,%.3f",name?name:"?",world::field<unsigned>(n,0),world::field<unsigned char>(n,0x9d),m.rot[0][1],m.rot[1][1],m.rot[2][1]);
        }
        log("smoke %s",phase==42?"sptfront":"sptaway");++phase;after=now+8500;return;
    }
    if(phase==45){log("smoke PASS spotlight probe completed");phase=9;return;}
    if((phase==32 || phase==34) && t && f){
        auto& item=phase==32?*f:*t;
        auto obj=world::lookup(item.ref);
        if(phase==34){f->on=false;eraseLight(*f);}
        call(park,obj);grip::hide(world::root(obj),true);
        auto pose=world::field<world::Pose>(world::root(obj),0x68);
        auto right=beam::unit(beam::cross(doorAxis,{0,0,1}));
        auto up=beam::cross(right,doorAxis);
        for(int j=0;j<3;++j){
            pose.rot[j][0]=j==0?right.x:j==1?right.y:right.z;
            pose.rot[j][1]=j==0?doorAxis.x:j==1?doorAxis.y:doorAxis.z;
            pose.rot[j][2]=j==0?up.x:j==1?up.y:up.z;
        }
        pose.scale=1.f;pose.pos=doorFace+doorAxis*3.f;
        item.heldPose=item.lensPose=pose;item.havePose=true;
        operate(item,obj,false);positionLight(item,obj,world::ptr(pc,0x40),now);
        ++phase;after=now+2000;return;
    }
    if((phase==33 || phase==35) && t && f){
        bool isFlare=phase==33;
        auto actual=nativePoint(world::root(world::lookup(isFlare?f->lightId:t->lampId(2))));
        float front=beam::dot(doorFace-world::field<world::Pose>(actual,0x68).pos,doorAxis);
        log("smoke doorway emitter=%s clearance=%.2f",isFlare?"held_flare":"held_torch",front);
        if(!actual || front<3.f || front>100.f || (!isFlare && !t->lightId)){log("smoke FAIL held light behind door");phase=9;return;}
        if(isFlare)log("smoke RT_FLARE");else log("smoke RT_BRIGHT");
        ++phase;after=now+13500;return;
    }
    if(phase==36){log("smoke PASS doorway RT placement");phase=9;return;}
    if(phase==11){
        auto stop=api->compile("begin Function {}\n player.SetRestrained 1\n DisablePlayerControls 1 0 0 0 0 0 0\nend");
        Value v{};if(stop)api->call(stop,nullptr,nullptr,&v,0);
        float yaw=world::field<Point>(pc,0x24).z;
        auto from=world::field<Point>(pc,0x30)+Point{10.f*std::sin(yaw),10.f*std::cos(yaw),65.f};
        auto t=drawItem(0,from);
        if(!t){
            auto add=api->compile("ref base\nbegin Function {base}\n player.AddItem base 1 1\nend");
            Value v{};if(add)api->call(add,nullptr,nullptr,&v,1,form(Torch));
            t=drawItem(0,from);
        }
        if(!track(t)){log("smoke FAIL beam setup");phase=9;return;}
        ids[0]=world::id(t);
        phase=16;return;
    }
    if(phase==16 && t && world::root(torch)){
        // A centre ray through a mesh seam still illuminates the same part of
        // the near wall, including when a distant wall is visible through it.
        std::array<beam::Sample,5> seam{};
        std::array<Point,5> directions{Point{0,1,0},Point{.075f,1,0},Point{-.075f,1,0},Point{0,1,.075f},Point{0,1,-.075f}};
        for(int j=0;j<5;++j){
            auto dir=beam::unit(directions[j]);
            seam[j]={dir,{(j?470.f:3250.f)/dir.y,{0,-1,0},true}};
        }
        auto split=beam::footprint(seam);
        if(split[0].weight<.63f || split[1].weight<.35f ||
           std::abs(split[0].offset.x)+std::abs(split[0].offset.z)>1.f ||
           std::abs(split[0].offset.y-470.f)>1.f){log("smoke FAIL edge focus");phase=9;return;}
        // Reversing the order of two valid surfaces must not exchange their emitters.
        std::array<beam::Spot,2> prior{};
        for(int j=0;j<2;++j){prior[j].seen=now;prior[j].depth=split[j].distance;}
        std::swap(split[0],split[1]);
        auto order=beam::match(prior,split,now+20);
        if(order[0]!=1 || order[1]!=0 || beam::blend(.8f,0,20)<.60f){
            log("smoke FAIL surface transition");phase=9;return;
        }
        // Isolate one rendered mesh so nearby walls cannot intercept the far ray.
        auto root=world::root(torch);
        auto center=world::field<world::Pose>(root,0x68).pos;
        Point axis{1,0,0};
        auto close=beam::pick(root,center-axis*70.f,axis,nullptr,nullptr);
        auto distant=beam::pick(root,center-axis*2800.f,axis,nullptr,nullptr);
        log("smoke beam_range near=%.2fm power=%.3f far=%.2fm power=%.3f",close.distance/70.f,beam::power(close.distance),distant.distance/70.f,beam::power(distant.distance));
        if(!close.mesh || !distant.mesh || std::abs(distant.distance-close.distance-2730.f)>1.f ||
           beam::dot(distant.normal,axis)>0 || !(beam::power(close.distance)>beam::power(distant.distance) && beam::power(distant.distance)>0)){
            log("smoke FAIL beam mesh range");phase=9;return;
        }
        float yaw=world::field<Point>(pc,0x24).z;
        auto camera=world::ptr(*reinterpret_cast<Ptr*>(0x11dea0c),0xa0);
        auto eye=world::field<world::Pose>(camera,0x68);
        if(!eye.pos.valid() || (eye.pos-world::field<Point>(pc,0x30)).length()>240.f){
            log("smoke FAIL invalid observer camera");phase=9;return;
        }
        Point forward{eye.rot[0][1],eye.rot[1][1],eye.rot[2][1]};
        // Match the observed eye's direction. SetAngleEx uses the game's
        // Euler order; solve its yaw/pitch pair from the rendered lens basis.
        auto from=eye.pos+forward*15.f+Point{0,0,-6};
        call(pose,torch,fixed(from.x),fixed(from.y),fixed(from.z),0,0,fixed(yaw*57.29578f),1);
        // Keep the fixture out of the measured pixels in both captures.
        grip::hide(world::root(torch),true);
        t->heldPose=eye;t->heldPose.pos=from;t->lensPose=eye;t->lensPose.pos=from;t->havePose=true;
        log("smoke view xyz=%.1f,%.1f,%.1f forward=%.3f,%.3f,%.3f",eye.pos.x,eye.pos.y,eye.pos.z,forward.x,forward.y,forward.z);
        log("smoke RT_DARK");after=now+7000;phase=12;return;
    }
    if(phase==12 && t){
        operate(*t,torch,false);after=now+4000;phase=13;return;
    }
    if(phase==13 && t){
        unsigned lit=0;
        for(unsigned j=0;j<5;++j){
            auto obj=world::lookup(t->lampId(j));
            if(!world::loose(obj))continue;
            ++lit;auto pos=world::field<Point>(obj,0x30);
            log("smoke RT_LAMP sample=%u id=%08x xyz=%.2f,%.2f,%.2f radius=%.2f",j,t->lampId(j),pos.x,pos.y,pos.z,world::field<float>(nativePoint(world::root(obj)),0xe0));
        }
        log("smoke RT_BRIGHT lamps=%u",lit);
        if(lit<2 || lit>3){log("smoke FAIL no target in front of torch");phase=9;return;}
        phase=14;after=now+11000;return;
    }
    if(phase==14 && t){
        static world::Pose level;static int step;static float maxMs,maxPositionError;
        LARGE_INTEGER frequency,begin,end;QueryPerformanceFrequency(&frequency);
        if(!step)level=t->lensPose;
        float angle=(step-12)*.0174533f;
        for(int j=0;j<3;++j){
            t->lensPose.rot[j][1]=level.rot[j][1]*std::cos(angle)+level.rot[j][2]*std::sin(angle);
            t->lensPose.rot[j][2]=-level.rot[j][1]*std::sin(angle)+level.rot[j][2]*std::cos(angle);
        }
        if(step){
            for(unsigned slot=0;slot<=2;++slot){
                auto lamp=world::lookup(t->lampId(slot));
                if(!world::loose(lamp))continue;
                auto native=nativePoint(world::root(lamp));
                if(!native){log("smoke FAIL visible light missing slot=%u",slot);phase=9;return;}
                auto actual=world::field<world::Pose>(native,0x68).pos;
                maxPositionError=std::max(maxPositionError,(actual-t->lastLight[slot]).length());
            }
        }
        t->rayAt=0;
        QueryPerformanceCounter(&begin);
        positionLight(*t,torch,world::ptr(pc,0x40),now);
        QueryPerformanceCounter(&end);
        maxMs=std::max(maxMs,float(1000.*(end.QuadPart-begin.QuadPart)/frequency.QuadPart));
        if(!world::loose(world::lookup(t->lampId(2)))){
            log("smoke FAIL pitch sweep lost lens light step=%d",step);phase=9;return;
        }
        ++step;after=now+90;
        if(step==25){
            log("smoke pitch_sweep samples=%d max_step_ms=%.3f max_emitter_error_units=%.3f",step,maxMs,maxPositionError);
            if(maxPositionError>2.f){log("smoke FAIL emitter position");phase=9;return;}
            log("smoke PASS RT session completed");phase=9;
        }
    }
}
