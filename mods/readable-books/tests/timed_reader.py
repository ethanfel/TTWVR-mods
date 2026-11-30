"""Build a lab-only overlay for measuring actual reader CPU time on page changes."""
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
out = Path(sys.argv[1]).resolve()
source = (root / "src/WorldBooks.cpp").read_text()
start = "    if (!scripts->call(updateScript"
end = " || result.type!=1"
a = source.index(start)
b = source.index(end, a)
call = source[a:b].removeprefix("    if (!")
source = source[:a] + """    LARGE_INTEGER before, after, frequency;
    QueryPerformanceCounter(&before);
    bool updated = """ + call + """;
    QueryPerformanceCounter(&after);
    QueryPerformanceFrequency(&frequency);
    double cost = 1000.0 * (after.QuadPart-before.QuadPart)/frequency.QuadPart;
    if (updated && result.type == 1 && result.number >= 10) {
        if (auto f = std::fopen("TTWVRReadableBooks.log", "a")) {
            std::fprintf(f, "lab_turn ref=%08x page=%d reader_ms=%.3f\\n", id,
                int(result.number)-10, cost);
            std::fclose(f);
        }
    }
    if (updated && cost > 4 && !(result.type==1 && result.number>=10)) {
        Value warm{};
        static void* query = scripts->compile("begin Function {}\\n SetFunctionValue (player.AuxVarGetFlt \\\"*_RBRWarmPage\\\")\\nend");
        if (query) scripts->call(query,nullptr,nullptr,&warm,0);
        if (auto f=std::fopen("TTWVRReadableBooks.log","a")) {
            std::fprintf(f,"lab_slow ref=%08x warm=%.0f reader_ms=%.3f\\n",id,warm.number,cost);
            std::fclose(f);
        }
    }
    if (!updated""" + source[b:]
src = out.parent / (out.name + ".cpp")
dll = out / "NVSE/Plugins/TTWVRReadableBooks.dll"
dll.parent.mkdir(parents=True, exist_ok=True)
src.write_text(source)
subprocess.run(["i686-w64-mingw32-g++", "-std=c++17", "-O2", "-static", "-shared", "-s",
                "-I", str(root/"src"), "-I", str(root/"build"), str(src), "-o", str(dll)],check=True)
path = Path("NVSE/user_defined_functions/RBR/World.txt")
world = (root/path).read_text()
body, end = world.rsplit("\nend", 1)
(out/path).parent.mkdir(parents=True, exist_ok=True)
(out/path).write_text(body+'\n SetFunctionValue (10 + (player.AuxVarGetFlt "*_RBRPage"))\nend'+end)
