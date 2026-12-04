// SPDX-License-Identifier: GPL-3.0-only
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "Clap.h"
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
    FILE* damaged=_wfopen(file,L"wb"); assert(damaged);
    std::fputs("damaged",damaged); std::fclose(damaged);
    assert(!storage.save(a,true,first) && !first.at(a.id).enabled);
    DeleteFileW(file);
    std::puts("Passed gesture, map selection, persistence, merge and malformed-file checks.");
}
