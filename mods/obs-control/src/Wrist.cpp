#include "Wrist.h"
#include "WristLayout.h"
#include "Panel.h"
#include "Trace.h"
#include "Preview.h"
#include <atomic>
#include <cstring>

namespace wrist {
namespace {
using Draw=void(__cdecl*)(Surface*,void*,void*,void*,void*,void*,void*,void*);
using Step=bool(__cdecl*)(int);
using Section=void(__cdecl*)(int);
using Input=void(__cdecl*)(void*,void*,int,int,int,int);
Draw nativeDraw;
Step nativeStep;
Section nativeSection;
Input nativeInput;
using RedrawDue=bool(__cdecl*)();
RedrawDue nativeRedrawDue;
std::atomic<bool> redrawPending{false};
MenuLayout menu;
std::atomic<bool> active{false};
std::atomic<unsigned> painted{0};
bool armed=false;
int previousButtons=0;
unsigned lastNotice=0;
studio::Picture previousPicture;
constexpr unsigned Ready=1, Record=2, Live=4, ReplayRunning=8;
int page() { return *menu.page; }
int category() { return *menu.category; }
void refresh() {
    // Called on the game thread before the menu tests its timer. Zero means never drawn.
    if (menu.lastRedraw) *menu.lastRedraw=0;
    else redrawPending=true;
}
void enter() {
    armed=false; painted=0; lastNotice=0; active=true; studio::visit(); refresh();
}
bool wrapsPast(int before,int direction) {
    return (direction==1 && before==4) || (direction==-1 && before==0);
}
bool __cdecl redrawDue() {
    const bool due=nativeRedrawDue();
    const bool pending=redrawPending.exchange(false);
    return due || pending;
}
unsigned flags(const studio::Status& s) {
    return (s.link==studio::Link::Ready && !s.busy ? Ready:0u) |
           (s.recording ? Record:0u) | (s.live ? Live:0u) |
           (s.replay==studio::Replay::Running ? ReplayRunning:0u);
}
void __cdecl section(int next) {
    if (page()!=next) reset();
    nativeSection(next);
}
bool __cdecl step(int direction) {
    if (page()!=2 || (direction!=1 && direction!=-1)) return nativeStep(direction);
    const int before=category();
    if (active) {
        // During OBS the native index stays at the edge reached by the original wrap.
        const int destination=direction>0 ? 0 : 4;
        if (before!=destination && !nativeStep(direction)) return false;
        reset(); refresh(); return true;
    }
    bool moved=nativeStep(direction);
    if (moved && wrapsPast(before,direction) && category()==(direction==1 ? 0 : 4)) enter();
    return moved;
}
// TTWVR 1.3.4 computes the next category in place. The sum is category + 5 + direction.
// The surrounding code has already refused a step that the menu does not allow.
extern "C" __attribute__((used,noinline)) int __cdecl obsWrapCategory(int sum) {
    const int before=category(), direction=sum-5-before, next=sum%5;
    if (page()!=2 || (direction!=1 && direction!=-1)) return next;
    if (active) {
        reset(); refresh();
        return direction>0 ? 0 : 4;
    }
    if (wrapsPast(before,direction)) enter();
    return next;
}
// The sum arrives in eax and the result leaves in edx. The host discards eax and ecx here.
__attribute__((naked)) void wrapCategory() {
    __asm__ volatile("pushl %eax\n\tcall _obsWrapCategory\n\taddl $4, %esp\n\tmovl %eax, %edx\n\tret");
}
void __cdecl draw(Surface* surface,void* model,void* a,void* b,void* c,void* d,void* e,void* f) {
    if (active && surface) {
        studio::visit();
        auto s=studio::read();
        auto frame=studio::preview();
        if (drawObsPanel(*surface,s,frame)) {
            static thread_local int prior=-1;
            int current=frame ? 1 : 0;
            if (current!=prior) { obsTrace(frame ? "WristBoy Program frame drawn" : "WristBoy waiting for frame"); prior=current; }
            painted=flags(s); return;
        }
        painted=0;
    }
    nativeDraw(surface,model,a,b,c,d,e,f);
}
void __cdecl input(void* owner,void* frame,int a,int b,int x,int y) {
    if (!active) { nativeInput(owner,frame,a,b,x,y); return; }
    studio::visit();
    auto s=studio::read();
    unsigned notice=flags(s) | (static_cast<unsigned>(s.link)<<4) |
                    (s.busy<<9) | (s.rejected<<10) | (s.paused<<11) | (s.reconnecting<<12) |
                    (static_cast<unsigned>(s.replay)<<13) | (static_cast<unsigned>(s.clip)<<15);
    auto picture=studio::preview();
    if (notice!=lastNotice || picture!=previousPicture) {
        lastNotice=notice; previousPicture=std::move(picture); refresh();
    }
    int buttons=(static_cast<unsigned char>(a)!=0) | ((static_cast<unsigned char>(x)!=0)<<1) |
                ((static_cast<unsigned char>(y)!=0)<<2);
    if (!buttons) armed=true;
    const int pressed=buttons & ~previousButtons;
    previousButtons=buttons;
    unsigned shown=painted.load();
    if (armed && (shown&Ready) && buttons && (buttons & (buttons-1))==0) {
        if (pressed==1) studio::press(studio::Action::Record,shown&Record);
        if (pressed==2) studio::press(studio::Action::Stream,shown&Live);
        if (pressed==4) studio::press(studio::Action::Replay,shown&ReplayRunning);
    }
}
struct Call { BYTE* site; const void* replacement; unsigned size=5; };
}
void reset() { active=false; painted=0; armed=false; previousButtons=0; }
bool install(HMODULE mod) {
    MenuLayout found;
    if (!findMenuLayout(mod,found)) return false;
    Call calls[5]={{found.draw.site,reinterpret_cast<void*>(draw)}, {found.input.site,reinterpret_cast<void*>(input)},
        {found.section.site,reinterpret_cast<void*>(section)}};
    unsigned sites=3;
    if (found.inlined()) calls[sites++]={found.wrap,reinterpret_cast<void*>(wrapCategory),wrapSize};
    else {
        calls[sites++]={found.step.site,reinterpret_cast<void*>(step)};
        calls[sites++]={found.redraw.site,reinterpret_cast<void*>(redrawDue)};
    }
    DWORD old[5]{};
    // Acquire permission for all sites before changing any. Two share a page,
    // so unwind their protections in reverse order.
    unsigned count=0;
    for (;count<sites;++count)
        if (!VirtualProtect(calls[count].site,calls[count].size,PAGE_EXECUTE_READWRITE,&old[count])) break;
    const bool ok=count==sites;
    if (ok) {
        menu=found;
        nativeDraw=reinterpret_cast<Draw>(menu.draw.target);
        nativeStep=reinterpret_cast<Step>(menu.step.target);
        nativeInput=reinterpret_cast<Input>(menu.input.target);
        nativeSection=reinterpret_cast<Section>(menu.section.target);
        nativeRedrawDue=reinterpret_cast<RedrawDue>(menu.redraw.target);
        for (unsigned i=0;i<sites;++i) {
            const auto& c=calls[i];
            auto* p=c.site;
            auto delta=static_cast<uint32_t>(reinterpret_cast<uintptr_t>(c.replacement)-reinterpret_cast<uintptr_t>(p+5));
            p[0]=0xe8;
            std::memcpy(p+1,&delta,4);
            std::memset(p+5,0x90,c.size-5);
            FlushInstructionCache(GetCurrentProcess(),p,c.size);
        }
    }
    while (count) { --count; DWORD unused; VirtualProtect(calls[count].site,calls[count].size,old[count],&unused); }
    return ok;
}
}
