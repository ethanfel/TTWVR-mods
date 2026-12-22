// SPDX-License-Identifier: GPL-3.0-only
// Included next to the controller state. Input and game threads share the
// recognizer via inputMutex. Disk writes only happen on the game thread.
namespace gesture {
namespace fs=std::filesystem;
holsters::GameReach model;
bool requested{}, traceRequested{};
std::atomic<bool> enabled{},playing{};
std::ofstream traceFile;
struct Row {
    double time;
    const char* event;
    int hand,slot,native;
    float grip,trigger;
    reach::Point head,palm,local;
    float yaw,gaze,score;
    int tracked,held;
    reach::RankedSlots ranking;
    float headingCorrection,headingResidual;
};
std::vector<Row> queued,writing;
unsigned dropped{};
double nextSample[2]{};
Row latest[2]{};
double returnPoll[2]{};
int lastReturn[2]{-1,-1};
holsters::Touch returnTouch[2];
int gloveGrip[2]{};
Ptr gameplayPlayer{};
// TTWVR 1.2 and later publish the result of its per-hand pickup preview, then a
// selected target while it waits for the flick, then the object in flight.
// The gesture adapter is installed only for hosts with these addresses.
int gloveStage(int h) {
    const auto& state=layout->gesture;
    if (at<Ptr>(host,state.pull+0xa0*h)) return 3;
    Ptr glove=host+state.glove+0x88*h;
    if (glove[0] && !glove[0x35] && at<Ptr>(glove,4)) return 3;
    if (host[state.locked+0x78*h]) return 2;
    return host[state.preview+state.previewStride*h] ? 1 : 0;
}
int glovePriority(int h) {
    return gloveGrip[h] ? gloveGrip[h] : gloveStage(h);
}
bool gloveTargetOnPress(Ptr pc,int h) {
    // A quick squeeze can skip the analog preview. Run the same target
    // query as TTWVR's glove preview, once, on a competing draw.
    if (!pc) return false;
    const auto& glove=layout->gesture;
    Ptr settings=fn<Ptr(__cdecl*)()>(glove.settings)();
    if (!settings || !settings[glove.gloveSetting]) return false;
    // Occupied, already gripping by glove, then the two-hand and reload tests.
    for (auto test:glove.handTests) if (fn<bool(__cdecl*)(int)>(test)(h)) return false;
    alignas(16) unsigned char target[0x90]{};
    using Query=bool(__cdecl*)(Ptr,int,Ptr,char*,unsigned);
    return fn<Query>(glove.query)(pc,h,target,nullptr,0);
}
double clock() {return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();}
fs::path directory;
void configure() {
    constexpr char ini[]=".\\Data\\NVSE\\Plugins\\TTWVRAdvancedHolsters.ini";
    requested=GetPrivateProfileIntA("Gestures","Enabled",0,ini)!=0;
    traceRequested=GetPrivateProfileIntA("Gestures","Trace",0,ini)!=0;
    if (!requested) return;
    if (const auto* local=_wgetenv(L"LOCALAPPDATA")) directory=fs::path(local)/"TTWVR"/"Holster Reach Calibrator";
}
bool prepare() {
    if (!requested || directory.empty()) return false;
    std::ifstream profile(directory/"profile-v2.txt");
    model.examples=reach::readProfile(profile);
    if (model.examples.empty()) { log("gesture_profile_missing_or_incomplete"); return false; }
    if (!traceRequested) return true;
    SYSTEMTIME t; GetLocalTime(&t);
    char id[80]; std::snprintf(id,sizeof id,"game-%04u%02u%02u-%02u%02u%02u-%lu",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,GetCurrentProcessId());
    auto dir=directory/"game-logs";
    std::error_code ec;
    fs::create_directories(dir,ec);
    traceFile.open(dir/(std::string(id)+".tsv"));
    if (!traceFile) {log("gesture_trace_unavailable");return true;}
    fs::copy_file(directory/"profile-v2.txt",dir/(std::string(id)+"-profile.txt"),ec);
    if(ec) log("gesture_trace_profile_copy_failed");
    queued.reserve(2048); writing.reserve(2048);
    traceFile<<"seconds\tevent\thand\tslot\tnative_or_result\tgrip\ttrigger\ttracked\theld\thead_x\thead_y\thead_z\tpalm_x\tpalm_y\tpalm_z\tbody_right\tbody_up\tbody_forward\tbody_yaw\thead_yaw\tmatch_distance_m\tclosest_slot\tclosest_cost\trunner_slot\trunner_cost\theading_correction_rad\theading_residual_rad\n";
    return true;
}
bool tracing{};
void queue(Row r) {
    if (!tracing) return;
    if (queued.size()<2048) queued.push_back(r); else ++dropped;
}
void eventLocked(int h,const char* event,int slot,int native=-1) {
    if (unsigned(h)>=2) return;
    Row row=latest[h]; row.time=clock();row.hand=h;row.event=event;row.slot=slot;row.native=native;
    queue(row);
}
void event(int h,const char* name,int slot,int result=-1) {
    if (!enabled) return;
    std::lock_guard guard(inputMutex);
    eventLocked(h,name,slot,result);
}
void flush() {
    if (!tracing) return;
    unsigned skipped;
    { std::lock_guard guard(inputMutex); queued.swap(writing); skipped=dropped; dropped=0; }
    if (skipped) traceFile<<"# dropped_rows="<<skipped<<'\n';
    for (const auto& r:writing) {
        char line[400];
        std::snprintf(line,sizeof line,"%.6f\t%s\t%d\t%d\t%d\t%.3f\t%.3f\t%d\t%d\t%.5f\t%.5f\t%.5f\t%.5f\t%.5f\t%.5f\t%.5f\t%.5f\t%.5f\t%.5f\t%.5f\t%.4f\t%d\t%.4f\t%d\t%.4f\t%.6f\t%.6f\n",r.time,r.event,r.hand,r.slot+1,r.native,r.grip,r.trigger,r.tracked,r.held,r.head.x,r.head.y,r.head.z,r.palm.x,r.palm.y,r.palm.z,r.local.x,r.local.y,r.local.z,r.yaw,r.gaze,r.score,holsters::mapped(r.ranking.first.slot)+1,r.ranking.first.distance,holsters::mapped(r.ranking.second.slot)+1,r.ranking.second.distance,r.headingCorrection,r.headingResidual);
        traceFile<<line;
    }
    writing.clear(); traceFile.flush();
}
void setPlaying(bool on,Ptr pc=nullptr) {
    std::lock_guard guard(inputMutex);
    gameplayPlayer=on ? pc : nullptr;
    if (playing.exchange(on)!=on) {
        model.interrupt();
        for (int h=0;h<2;++h) {returnPoll[h]=0;lastReturn[h]=-1;returnTouch[h]={};gloveGrip[h]=0;}
        eventLocked(0,on?"gameplay_begin":"gameplay_end",-1);
    }
}
void sample(Ptr f,bool ok,int (&entered)[2]) {
    const double now=clock();
    bool valid=ok && f && f[0x12c] && f[0x1c] && f[0x1d];
    reach::BodyPose pose{};
    float value[2]{},trigger[2]{};
    if (valid) {
        pose.head=at<reach::Point>(f);
        const auto q=at<std::array<float,4>>(f,12);
        valid=std::isfinite(reach::length(pose.head)) && std::all_of(q.begin(),q.end(),[](float v){return std::isfinite(v);});
        pose.gaze=reach::horizontalGaze(-2*(q[0]*q[2]+q[3]*q[1]),2*(q[0]*q[0]+q[1]*q[1])-1);
        for (int h=0;h<2;++h) {
            unsigned off=0x40+0x40*h;
            auto p=at<reach::Point>(f,off);
            value[h]=at<float>(f,0x118+4*h);trigger[h]=at<float>(f,0x110+4*h);
            if(f[off+0x1c] && f[off+0x1d] && std::isfinite(reach::length(p)) && std::isfinite(value[h])) pose.hands[h]=p;
        }
    }
    if(valid) model.sample(pose,value,now); else model.interrupt();
    for (int h=0;h<2;++h) {
        auto& hand=model.hands[h];
        const int stage=gloveStage(h);
        if (!hand.grip.down || !valid || !pose.hands[h]) gloveGrip[h]=0;
        else if (stage) gloveGrip[h]=stage;
        entered[h]=hand.tap && !stage && !gloveGrip[h] ? hand.contact : -1;
        Row prev=latest[h];
        latest[h]={now,"pose",h,hand.contact,-1,value[h],trigger[h],pose.head,pose.hands[h].value_or(reach::Point{}),hand.point,model.heading.radians(),pose.gaze.value_or(NAN),hand.matchDistance,int(valid&&model.aligned&&pose.hands[h].has_value()),int(hand.grip.down),hand.edge||hand.up?hand.ranking:reach::RankedSlots{},model.heading.frameCorrection(),model.heading.residual()};
        if (now>=nextSample[h] || prev.tracked!=latest[h].tracked) {queue(latest[h]);nextSample[h]=now+.025;}
        if(hand.tap) eventLocked(h,"recognized",hand.contact);
        if (now-returnPoll[h]<.12 && value[h]>.35f && !hand.edge && latest[h].tracked) {
            auto& touch=returnTouch[h];
            auto tick=GetTickCount();
            int slot=hand.weaponReturn(model.examples,h,now);
            touch.locate(slot,tick);
            int pulse=touch.poll(true,tick);
            if (pulse>=0) eventLocked(h,"return_touch",pulse);
            entered[h]=pulse;
        } else {
            // The haptic for the drawing grip already marks that pocket.
            returnTouch[h]={};
            if (hand.edge) returnTouch[h].latched=hand.contact;
        }
        if(hand.edge || hand.up) eventLocked(h,hand.edge?"grip":"release",hand.contact);
    }
}
int nearby(int h) {
    if (unsigned(h)>=2 || !playing) return -1;
    std::lock_guard guard(inputMutex);
    if (glovePriority(h)) return -1;
    return model.hands[h].nearby(clock());
}
int weaponReturn(int h,bool releasing) {
    if (!enabled) return -2;
    if (unsigned(h)>=2 || !playing) return -1;
    std::lock_guard guard(inputMutex);
    double now=clock();
    int slot=model.hands[h].weaponReturn(model.examples,h,now);
    // A draw already pulsed at its starting pocket. Only buzz again on
    // a distinct return after the player withdraws the weapon.
    if (now-returnPoll[h]>.12 && slot>=0 && model.hands[h].nearby(now)==slot)
        returnTouch[h].latched=slot;
    if (releasing || now-returnPoll[h]>.12 || lastReturn[h]!=slot)
        eventLocked(h,releasing?"return_release":"return_candidate",slot);
    returnPoll[h]=now;
    lastReturn[h]=slot;
    return slot;
}
int claim(int h,int original) {
    if (unsigned(h)>=2 || !playing) return -1;
    std::unique_lock guard(inputMutex);
    int slot=model.hands[h].take(clock());
    int stage=glovePriority(h);
    if (!stage && slot>=0 && gameplayPlayer) {
        Ptr pc=gameplayPlayer;
        guard.unlock();
        bool targeted=gloveTargetOnPress(pc,h);
        guard.lock();
        if (!playing || gameplayPlayer!=pc) return -1;
        if (targeted) stage=1;
    }
    if (stage) {
        if (model.hands[h].grip.down) gloveGrip[h]=stage;
        eventLocked(h,"glove_priority",slot,stage);
        slot=-1;
    }
    eventLocked(h,"native_candidate",slot,original+1);
    return slot;
}
}
