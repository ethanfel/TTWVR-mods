// SPDX-License-Identifier: GPL-3.0-only
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "Clap.h"
#include "GainGesture.h"
#include "Storage.h"
#include <cassert>
#include <limits>
#include <cstdio>

int main() {
    enum Distance { closeTogether, apart };
    auto pose=[](DoubleClap& c, int t, Distance range, bool ok=true) {
        return c.sample(t,range==closeTogether ? .01f : .10f,ok);
    };
    DoubleClap c;
    assert(!pose(c,100,apart) && !pose(c,200,closeTogether) && !pose(c,320,closeTogether));
    assert(!pose(c,390,apart) && pose(c,500,closeTogether));
    assert(!pose(c,600,apart) && !pose(c,700,closeTogether));
    c={};
    assert(!pose(c,100,apart) && !pose(c,200,closeTogether) && !pose(c,300,apart));
    assert(!pose(c,350,closeTogether,false) && !pose(c,450,closeTogether));
    c={};
    assert(!pose(c,100,apart) && !pose(c,200,closeTogether) && !pose(c,300,apart) && !pose(c,610,closeTogether));
    c={};
    assert(!pose(c,100,apart) && !pose(c,200,closeTogether) && !pose(c,240,apart) && !pose(c,270,closeTogether));
    c={};
    assert(!pose(c,100,apart) && !pose(c,200,closeTogether));
    for (int t=300;t<=1500;t+=100) assert(!pose(c,t,apart));
    assert(!pose(c,1600,closeTogether));
    c={};
    assert(!pose(c,100,apart) && !pose(c,200,closeTogether) && !pose(c,300,apart));
    assert(!c.sample(350,std::numeric_limits<float>::quiet_NaN(),true) && !pose(c,500,closeTogether));

    using Action = GainGesture::Action;
    GainGesture g;
    g.start(100,50);
    for (int t=100;t<=700;t+=100) assert(g.sample(t,.12f,true,true).action==Action::none);
    assert(g.sample(800,.32f,true,true).action==Action::none);
    assert(g.sample(900,.4f,true,true).action==Action::none);
    assert(g.sample(1150,.41f,true,true).action==Action::none);
    assert(g.sample(1230,.40f,true,true).action==Action::anchored);
    assert(g.sample(1900,.405f,true,true).action==Action::none);
    auto dim=g.sample(2000,.305f,true,true);
    assert(dim.action==Action::preview && dim.percent==30);
    auto bright=g.sample(2100,.505f,true,true);
    assert(bright.action==Action::preview && bright.percent==70);
    assert(g.sample(2500,.508f,true,true).action==Action::none);
    auto done=g.sample(2620,.507f,true,true);
    assert(done.action==Action::commit && done.percent==70 && !g.active());
    g.start(3000,70);
    assert(g.sample(3050,.5f,true,false).action==Action::none);
    assert(g.sample(3350,.5f,true,true).action==Action::none);
    assert(g.sample(3700,.5f,true,true).action==Action::anchored);
    assert(g.sample(3900,.85f,true,true).percent==140);
    assert(g.sample(4000,.86f,true,false).action==Action::cancel);
    g.start(100,50);
    assert(g.sample(100,.65f,true,true).action==Action::none);
    assert(g.sample(450,.65f,true,true).action==Action::anchored);
    assert(g.sample(600,.05f,true,true).percent==5);
    assert(g.sample(700,1.80f,true,true).percent==150);
    assert(g.sample(800,1.80f,false,true).action==Action::cancel);
    g.start(100,50);
    assert(g.sample(3200,.52f,true,false).action==Action::cancel);

    const Area a{"fnv.esm|000001","A","lighting",true}, b{"fnv.esm|000002","B","lighting",true};
    const Area room{"ttw.esm|000003","C","lighting",true}, other{"key","D","other",true};
    const Area unknown{"no-image","Unknown","",true};
    Map choices;
    assert(choose(choices,a,true).enabled);
    choices[a.id]={a,true};
    assert(choose(choices,b,false).enabled && !choose(choices,other,false).enabled);
    assert(!choose(choices,unknown,false).enabled);
    choices[b.id]={b,false};
    assert(choose(choices,a,false).enabled && !choose(choices,b,true).enabled);
    assert(!choose(choices,room,false).enabled && choose(choices,room,true).enabled);
    Area outdoor{"w@-2,3","West","w",false,-2,3};
    choices[outdoor.id]={outdoor,true};
    Area neighbor{"w@-1,4","","w",false,-1,4};
    assert(choose(choices,neighbor,false).enabled);
    neighbor.x=0; assert(!choose(choices,neighbor,false).enabled);
    neighbor.x=-1; neighbor.group="another-world"; assert(!choose(choices,neighbor,false).enabled);
    Map copy;
    assert(decode(encode(choices),copy) && encode(copy)==encode(choices));
    assert(!decode("broken header",copy) && encode(copy)==encode(choices));
    assert(!decode(std::string(mapHeader)+"\na\tb\tinterior\tc\t12?\t0\tOn\n",copy));

    wchar_t tmp[MAX_PATH], file[MAX_PATH];
    assert(GetTempPathW(MAX_PATH,tmp) && GetTempFileNameW(tmp,L"rtm",0,file));
    DeleteFileW(file);
    Storage storage; storage.path=file;
    Map first, second;
    assert(storage.save(a,false,first) && storage.read(second) && !second.at(a.id).enabled);
    assert(storage.save(b,false,second) && storage.save(a,true,first));
    assert(first.size()==2 && first.at(a.id).enabled && !first.at(b.id).enabled);
    Area legacy=a; legacy.group.clear();
    assert(storage.save(legacy,false,second));
    assert(storage.save(a,std::nullopt,first) && !first.at(a.id).enabled && first.at(a.id).area.group==a.group);
    assert(storage.save(other,std::nullopt,first) && !first.count(other.id));
    assert(!storage.save(a,std::nullopt,first,65));
    assert(storage.save(a,true,first) && storage.save(a,std::nullopt,first,65));
    assert(storage.read(second) && second.at(a.id).gain==65);
    assert(storage.save(a,false,first) && first.at(a.id).gain==65);
    assert(storage.save(a,true,first) && choose(first,a,false).gain==65);
    assert(choose(first,room,false).gain==0); // disagreeing on/off votes
    assert(storage.save(b,true,second) && choose(second,room,false).gain==65);
    assert(storage.save(b,std::nullopt,second,80) && choose(second,room,false).gain==0);
    assert(choose(second,a,false).gain==65 && choose(second,b,false).gain==80);
    assert(storage.save(b,std::nullopt,second,65) && choose(second,room,false).gain==65);
    assert(choose(second,other,true).gain==0);
    assert(storage.save(a,false,first));
    FILE* damaged=_wfopen(file,L"wb"); assert(damaged);
    std::fputs("damaged",damaged); std::fclose(damaged);
    assert(!storage.save(a,true,first) && !first.at(a.id).enabled);
    DeleteFileW(file);
    std::puts("Passed gesture, map selection, persistence, merge and malformed-file checks.");
}
