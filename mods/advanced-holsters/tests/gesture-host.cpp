// SPDX-License-Identifier: GPL-3.0-only
// Windows-only fixture. Map the real host in this disposable process, with
// a synthetic controller frame. Do not initialize the host or start Fallout.
#include "../Plugin.cpp"
#include <cstdlib>
#include <iostream>

#define CHECK(expr) do { if (!(expr)) { std::cerr << "Failed at line " << __LINE__ << ": " #expr << '\n'; return 3; } } while (false)

int main(int argc,char** argv) {
    if (argc!=2 || !LoadLibraryExA(argv[1],nullptr,DONT_RESOLVE_DLL_REFERENCES) || !identify()) return 1;
    CHECK(gestureBranches(false));
    const auto& sites=layout->gesture;
    for(auto site:{layout->calls.candidate,layout->test.nearCall,sites.lookups[0],sites.lookups[1],sites.lookups[2]}) {
        Ptr p=host+site;
        CHECK(*p==0xe8 && p+5+at<int>(p,1)==host+layout->holster.nearPoint);
    }
    CHECK(gestureBranches(true));
    CHECK(host[sites.rim]==0x90 && host+sites.miss+6+at<int>(host,sites.miss+2)==host+sites.next);
    CHECK(replaceNativeHover());
    // Every remaining hook site must still call the function this layout names.
    for(auto [site,target]:{std::pair{layout->calls.gateFirst,layout->holster.gate},{layout->calls.gateSecond,layout->holster.gate},
        {layout->calls.early,layout->holster.resolve},{layout->calls.drawResolve,layout->holster.resolve},
        {layout->calls.gateResolve,layout->holster.resolve},{layout->calls.slotResolve,layout->holster.resolve},
        {layout->calls.equipResolve,layout->holster.resolve},{layout->calls.preview,layout->menu.slotPreview},
        {layout->calls.draw,layout->holster.draw},{layout->calls.wrist,layout->menu.assign},
        {layout->release.fillCalls[0],layout->release.fillEmpty},{layout->release.fillCalls[1],layout->release.fillEmpty},
        {layout->release.fillCalls[2],layout->release.fillEmpty},{layout->release.dropCalls[0],layout->release.drop},
        {layout->release.dropCalls[1],layout->release.drop},{layout->release.dropCalls[2],layout->release.drop}}) {
        CHECK(host[site]==0xe8 && host+site+5+at<int>(host,site+1)==host+target);
    }
    gesture::configure();gesture::requested=true;gesture::traceRequested=true;
    const auto profile=std::filesystem::path(_wgetenv(L"LOCALAPPDATA"))/"TTWVR"/"Holster Reach Calibrator"/"profile-v2.txt";
    gesture::directory=std::filesystem::current_path()/("fixture-"+std::to_string(GetCurrentProcessId()));
    std::filesystem::create_directories(gesture::directory);
    std::filesystem::copy_file(profile,gesture::directory/"profile-v2.txt",std::filesystem::copy_options::overwrite_existing);
    CHECK(gesture::prepare() && gesture::traceFile.is_open());
    gesture::tracing=true;
    gesture::enabled=true;ready=true;gesture::setPlaying(true);
    // Give the native detector a deliberately wrong sphere at the origin.
    const bool newer=layout->timestamp==0x6b28607c;
    const unsigned centersReady=newer?0x17479cb:0x19186bb, enabledSlots=newer?0x1747a60:0x1918750;
    host[centersReady]=1;std::memset(host+enabledSlots,0,8);host[enabledSlots]=1;
    const float sphere[4]={0,0,0,.2f};std::memcpy(host+layout->test.centers,sphere,sizeof sphere);
    CHECK(fn<Nearby>(layout->holster.nearPoint)(0,0,0,nullptr,0,1)==0);
    // Wire the exact native call sites the game and companion mods use.
    Hook onGrip{host+layout->calls.candidate,host+layout->holster.nearPoint,address(candidate)};
    Hook onQuery{host+layout->test.nearCall,host+layout->holster.nearPoint,address(nearbyGesture)};
    CHECK(patch(onGrip,onGrip.original,onGrip.replacement));
    CHECK(patch(onQuery,onQuery.original,onQuery.replacement));
    auto target=[](const Hook& hook){return reinterpret_cast<Nearby>(hook.site+5+at<int>(hook.site,1));};
    unsigned char frame[0x130]{};
    for (auto off:{0,0x40,0x80}) {float w=1;std::memcpy(frame+off+24,&w,4);frame[off+28]=frame[off+29]=1;}
    frame[0x12c]=1; reach::Point head{0,1.64f,0},left{-.25f,1.f,-.12f};
    std::memcpy(frame,&head,sizeof head);std::memcpy(frame+0x40,&left,sizeof left);
    auto sample=[&](reach::Point p,float grip,float trigger) {
        reach::Point right{p.x,head.y+p.y,-p.z};
        std::memcpy(frame+0x80,&right,sizeof right);std::memcpy(frame+0x11c,&grip,4);
        std::memcpy(frame+0x114,&trigger,4);Input<0>::process(nullptr,frame,true);
    };
    reach::Point front{.19f,-.15f,.56f};
    sample(front,0,0);sample(front,1,0);
    CHECK(target(onGrip)(0,0,0,nullptr,0,1)==-1);
    sample(front,0,0);
    auto& e=gesture::model.examples;
    auto ex=std::find_if(e.begin(),e.end(),[](auto& v){return v.hand==1 && v.slot==4 && v.route==0;});
    CHECK(ex!=e.end());auto end=ex->stroke.end;
    auto reachChest=[&] {
        for (unsigned i=0;i<55;++i) {
            float t=std::min(1.f,i/35.f);
            sample({front.x+(end.x-front.x)*t,front.y+(end.y-front.y)*t,front.z+(end.z-front.z)*t},0,1);
            Sleep(8);
        }
    };
    // Both the partial-squeeze preview and the press use this target query.
    for (unsigned site:sites.queryCalls) {
        CHECK(host[site]==0xe8 && host+site+5+at<int>(host,site+1)==host+sites.query);
    }
    reachChest();
    CHECK(target(onQuery)(0,0,0,nullptr,0,1)==5);
    host[sites.preview+sites.previewStride]=1; // Right glove has a valid pickup preview.
    sample(end,1,1);
    CHECK(at<float>(frame,0x114)==1 && target(onQuery)(0,0,0,nullptr,0,1)==-1);
    host[sites.preview+sites.previewStride]=0;
    CHECK(target(onGrip)(0,0,0,nullptr,0,1)==-1 && !pulls[1].alternate);
    CHECK(!gesture::glovePriority(0) && gesture::glovePriority(1));
    sample(front,0,0);
    CHECK(!gesture::glovePriority(1));
    host[sites.locked]=1; // Left hand has locked on and is waiting for the flick.
    CHECK(gesture::gloveStage(0)==2 && !gesture::gloveStage(1));
    reachChest();
    CHECK(target(onQuery)(0,0,0,nullptr,0,1)==5);
    sample(end,1,1);
    CHECK(target(onGrip)(0,0,0,nullptr,0,1)==5 && pulls[1].alternate);
    CHECK(target(onGrip)(0,0,0,nullptr,0,1)==-1);
    CHECK(pulls[1].alternate && AdvancedGestureSlotV1(1)==5);
    CHECK(AdvancedGestureReturnSlotV1(1,0)==5);
    host[sites.locked]=0;
    // Losing the controller while holding a weapon must clear its draw
    // history without preventing a holster return on reacquisition.
    frame[0x9d]=0; sample(end,1,0); CHECK(AdvancedGestureReturnSlotV1(1,0)==-1);
    frame[0x9d]=1; sample(end,1,0);
    CHECK(AdvancedGestureReturnSlotV1(1,0)==5 && target(onGrip)(0,0,0,nullptr,0,1)==-1);
    sample(end,0,0); CHECK(AdvancedGestureReturnSlotV1(1,1)==5);
    sample(front,1,0); CHECK(AdvancedGestureReturnSlotV1(1,0)==-1);
    gesture::setPlaying(false);
    CHECK(AdvancedGestureReturnSlotV1(1,0)==-1);
    CHECK(AdvancedGestureSlotV1(1)==-1);
    gesture::flush();gesture::traceFile.close();
    bool capture=false,snapshot=false;
    for (const auto& entry:std::filesystem::directory_iterator(gesture::directory/"game-logs")) {
        if(entry.path().extension()==".txt") {
            snapshot=std::filesystem::file_size(entry)==std::filesystem::file_size(profile);
            continue;
        }
        std::ifstream in(entry.path());
        std::string contents{std::istreambuf_iterator<char>(in),{}};
        capture=contents.find("\tpose\t1\t")!=std::string::npos &&
                contents.find("\tgrip\t1\t6\t")!=std::string::npos &&
                contents.find("\tnative_candidate\t1\t0\t1\t")!=std::string::npos &&
                contents.find("\tnative_candidate\t1\t6\t1\t")!=std::string::npos &&
                contents.find("\tglove_priority\t1\t6\t1\t")!=std::string::npos &&
                contents.find("runner_cost")!=std::string::npos &&
                contents.find("\treturn_release\t1\t6\t")!=std::string::npos;
    }
    CHECK(capture && snapshot);
    std::cout<<"PASS glove priority on competing grip, independent opposite hand, ordinary draw after release\n";
    std::cout<<"PASS trace of missed and accepted grabs plus matching calibration snapshot\n";
    std::cout<<"PASS real host layout, ignored native sphere, right-chest ALT slot 6, single claim, companion query and menu reset\n";
}
