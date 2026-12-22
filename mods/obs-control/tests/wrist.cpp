// Use an inert copy of the real TTWVR image. Its game entry points are never executed here.
#include "../src/Wrist.cpp"
#include <array>
#include <cstdio>
#include <cwchar>

namespace {
studio::Status status;
int draws, commands;
studio::Action pressed;
bool expectedActive;
bool __cdecl simulateStep(int direction) {
    auto* value=const_cast<int*>(wrist::menu.category);
    *value=(*value+5+direction)%5;
    return true;
}
void writeByte(BYTE* address,BYTE value) {
    DWORD old;
    if (!VirtualProtect(address,1,PAGE_EXECUTE_READWRITE,&old)) std::abort();
    *address=value;
    VirtualProtect(address,1,old,&old);
    FlushInstructionCache(GetCurrentProcess(),address,1);
}
// Runs the replaced category arithmetic as TTWVR 1.3.4 does.
void wrapStep(BYTE* hook,int direction) {
    int sum=*wrist::menu.category+5+direction, next=0;
    __asm__ volatile("call *%2" : "=d"(next), "+a"(sum) : "r"(hook) : "ecx","cc","memory");
    *const_cast<int*>(wrist::menu.category)=next;
}
BYTE* destination(BYTE* site) {
    std::int32_t delta;
    std::memcpy(&delta,site+1,4);
    return site+5+delta;
}
}
namespace studio {
void visit() {}
Status read() {return status;}
Picture preview() {return {};}
void press(Action action,bool active) {++commands; pressed=action; expectedActive=active;}
}
bool drawObsPanel(Surface&,const studio::Status&,const studio::Picture&) {++draws; return true;}

int wmain(int argc,wchar_t** argv) {
    if (argc!=3) return 2;
    auto module=LoadLibraryExW(argv[2],nullptr,DONT_RESOLVE_DLL_REFERENCES);
    if (!module) {std::fprintf(stderr,"Could not map TTWVR: %lu\n",GetLastError()); return 3;}
    auto* base=reinterpret_cast<BYTE*>(module);
    wrist::MenuLayout m;
    if (!wrist::findMenuLayout(module,m)) {std::puts("Menu layout missing"); return 4;}
    if (std::wcscmp(argv[1],L"1.3.4")==0) {
        if (!m.inlined() || m.draw.site!=base+0x9bd40 || m.input.site!=base+0xac80c || m.section.site!=base+0xac541 ||
            m.wrap!=base+0xac6ce || m.lastRedraw!=reinterpret_cast<long long*>(base+0x1445298) ||
            m.page!=reinterpret_cast<int*>(base+0x14472d0) || m.category!=reinterpret_cast<int*>(base+0xdce15c)) return 5;
        // A changed divisor or a mismatched category operand must leave the host untouched.
        for (auto* mismatch : {m.wrap+2,m.wrap+0xa}) {
            const BYTE saved=*mismatch;
            writeByte(mismatch,saved^1);
            if (wrist::install(module) || destination(m.draw.site)!=m.draw.target) return 7;
            writeByte(mismatch,saved);
        }
        if (!wrist::install(module) || m.wrap[0]!=0xe8 || m.wrap[5]!=0x90 || m.wrap[7]!=0x90 || m.wrap[8]!=0x89) return 9;
        for (auto call:{m.draw,m.input,m.section}) if (destination(call.site)==call.target) return 10;
        auto* hook=destination(m.wrap);
        auto& page=*const_cast<int*>(m.page);
        auto& category=*const_cast<int*>(m.category);
        page=2;
        for (category=0;category<4;) { const int before=category; wrapStep(hook,1); if (category!=before+1 || wrist::active) return 11; }
        *m.lastRedraw=123;
        wrapStep(hook,1);
        if (!wrist::active || category!=0 || *m.lastRedraw) return 12;
        auto draw=reinterpret_cast<wrist::Draw>(destination(m.draw.site));
        auto input=reinterpret_cast<wrist::Input>(destination(m.input.site));
        status.link=studio::Link::Ready; status.replay=studio::Replay::Running;
        Surface surface{};
        draw(&surface,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr);
        if (draws!=1) return 13;
        for (int button:{0,1,2}) {
            input(nullptr,nullptr,0,0,0,0);
            input(nullptr,nullptr,button==0,0,button==1,button==2);
            studio::Action want[]={studio::Action::Record,studio::Action::Stream,studio::Action::Replay};
            if (commands!=button+1 || pressed!=want[button] || expectedActive!=(button==2)) return 14;
        }
        wrapStep(hook,1); if (wrist::active || category!=0) return 15;  // OBS to the first category
        wrapStep(hook,-1); if (!wrist::active || category!=4) return 16; // back over the edge
        wrapStep(hook,-1); if (wrist::active || category!=4) return 17;  // OBS to the last category
        page=1; category=4; wrapStep(hook,1); if (wrist::active || category!=0) return 18;
        std::puts("TTWVR 1.3.4: three calls, category wrap, tab navigation, A/X/Y routing and incompatible-layout fallback passed.");
        return 0;
    }
    const std::array<wrist::MenuCall,5> calls={m.draw,m.step,m.input,m.section,m.redraw};
    // Independent offsets from the released DLLs, used only by this test.
    struct Fixture {
        const wchar_t* version;
        std::array<unsigned,5> sites;
        unsigned page, category;
    };
    constexpr Fixture fixtures[]={
        {L"1.1.7",{0x12bc66,0x13ca91,0x13cb88,0x13ca61,0x101bfe},0x124aa20,0xf7d12c},
        {L"1.1.8",{0x138056,0x149651,0x149748,0x149621,0x10be2e},0x1456ed0,0x118812c},
        {L"1.2",{0x13ddc6,0x14f701,0x14f7fe,0x14f6d1,0x10ecee},0x153e360,0x126f12c},
        {L"1.1.9",{0x139246,0x14a861,0x14a95e,0x14a831,0x10cfee},0x14e4060,0x121512c}
    };
    const Fixture* expected=nullptr;
    for (const auto& f:fixtures) if (std::wcscmp(argv[1],f.version)==0) expected=&f;
    if (!expected) return 2;
    for (size_t i=0;i<calls.size();++i)
        if (calls[i].site!=base+expected->sites[i] || destination(calls[i].site)!=calls[i].target) return 5;
    if (m.page!=reinterpret_cast<int*>(base+expected->page) ||
        m.category!=reinterpret_cast<int*>(base+expected->category)) return 6;

    // Model a changed redraw routine, then mismatched category read/write operands.
    for (auto* mismatch : {m.redraw.target,m.step.target+0xdc}) {
        BYTE saved=*mismatch;
        writeByte(mismatch,saved^1);
        if (wrist::install(module)) return 7;
        for (auto call:calls) if (destination(call.site)!=call.target) return 8;
        writeByte(mismatch,saved);
    }
    if (!wrist::install(module)) return 9;
    for (auto call:calls) if (destination(call.site)==call.target) return 10;
    wrist::nativeStep=simulateStep;
    *const_cast<int*>(m.page)=2;
    *const_cast<int*>(m.category)=4;
    auto step=reinterpret_cast<wrist::Step>(destination(m.step.site));
    auto draw=reinterpret_cast<wrist::Draw>(destination(m.draw.site));
    auto input=reinterpret_cast<wrist::Input>(destination(m.input.site));
    if (!step(1) || !wrist::active) return 11;
    status.link=studio::Link::Ready; status.replay=studio::Replay::Running;
    Surface surface{};
    draw(&surface,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr);
    if (draws!=1) return 12;
    for (int button:{0,1,2}) {
        input(nullptr,nullptr,0,0,0,0);
        input(nullptr,nullptr,button==0,0,button==1,button==2);
        studio::Action want[]={studio::Action::Record,studio::Action::Stream,studio::Action::Replay};
        if (commands!=button+1 || pressed!=want[button] || expectedActive!=(button==2)) return 13;
    }
    if (!step(-1) || wrist::active || *m.category!=4) return 14;
    std::printf("TTWVR %ls: five calls, tab navigation, A/X/Y routing and incompatible-layout fallback passed.\n",argv[1]);
    return 0;
}
