// SPDX-License-Identifier: GPL-3.0-only
// Loads a real TTWVR.dll (without starting it) and checks the native hooks used by the addon.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <windows.h>
#include <cstdio>
#include "OriginalWalking.h"
#include "NativeSprint.h"
#include "VirtualPad.h"

#define CHECK(x) do { if(!(x)) { std::printf("FAIL %s:%d %s\n",__FILE__,__LINE__,#x); return 1; } } while(0)
int main(int argc,char** argv) {
    CHECK(argc==2);
    auto host=reinterpret_cast<unsigned char*>(LoadLibraryExA(argv[1],nullptr,DONT_RESOLVE_DLL_REFERENCES));
    CHECK(host);
    const auto nt=reinterpret_cast<IMAGE_NT_HEADERS32*>(host+reinterpret_cast<IMAGE_DOS_HEADER*>(host)->e_lfanew);
    const bool current=nt->FileHeader.TimeDateStamp==0x6b28607c;
    CHECK(current || nt->FileHeader.TimeDateStamp==0x6b0f3ded);
    const auto& sprint=current ? nativeSprint::v134 : nativeSprint::v120;
    const auto& pad=current ? walk::pad134 : walk::pad120;

    const auto operand=nativeSprint::toggleState(host+sprint.toggle,sprint);
    CHECK(operand && nativeSprint::operand(operand)==nativeSprint::address(host+sprint.active));

    // Neither host's flag nor virtual pad needs a running game.
    CHECK(walk::findDirectionHold(host,pad)==host+pad.holdFlag);
    const auto state=walk::findVirtualPad(host,pad);
    CHECK(state);
    DWORD old;
    CHECK(VirtualProtect(state,sizeof(*state),PAGE_READWRITE,&old) || old==PAGE_READWRITE);

    // Read a held stick through the host's own XInput reader, then release it.
    using Reader=DWORD (__stdcall*)(DWORD,void*);
    const auto read=reinterpret_cast<Reader>(host+pad.readers[0]-0x15);
    unsigned char seen[16]{};
    *state={}; state->packet=7; state->left=0x7fff0000; state->previousLeft=0x7fff0000; state->revision=7; state->active=1;
    CHECK(read(0,seen)==0 && reinterpret_cast<const LONG*>(seen)[2]==0x7fff0000);
    CHECK(state->release(0x7fff0000));
    CHECK(read(0,seen)==0 && reinterpret_cast<const LONG*>(seen)[2]==0 && reinterpret_cast<const LONG*>(seen)[0]==8);
    CHECK(state->previousLeft==0 && state->revision==8);

    // The rewritten calls must reach the wrappers and leave the rest untouched.
    CHECK(nativeSprint::install(host,sprint));
    const auto calls=[&](unsigned at) { return nativeSprint::address(host+at+5)+nativeSprint::operand(host+at+1); };
    CHECK(calls(sprint.recoveryCall)==static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&nativeSprint::limitRecovery)));
    CHECK(calls(sprint.drainCall)==static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&nativeSprint::charge)));
    CHECK(calls(sprint.entryCall)==static_cast<std::uint32_t>(current ? reinterpret_cast<std::uintptr_t>(&nativeSprint::entryValue)
                                                                      : reinterpret_cast<std::uintptr_t>(&nativeSprint::entryAP)));
    CHECK(nativeSprint::operand(host+sprint.speedInstruction+4)==nativeSprint::address(&nativeSprint::multiplier));
    CHECK(nativeSprint::operand(host+sprint.minimumInstruction+4)==nativeSprint::address(&nativeSprint::minimumToContinue));
    CHECK(!nativeSprint::install(host,sprint)); // A second pass must refuse modified code.
    std::printf("PASS %s sprint, auto-walk and virtual pad\n",current?"1.3.4":"1.2");
}
