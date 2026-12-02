"""Local integration harness for the existing isolated Monado + TTWVR installation."""
import configparser
import os
import subprocess
import sys
import shutil
import signal
import tempfile
import base64
import json
import time
import zipfile
from pathlib import Path

project=Path(__file__).resolve().parents[1]
base=Path(os.environ.get("RBR_LAB_ROOT", project.parents[2]))
lab=base/"local/lockpick-lab"
instance=lab/"instance"
profile=instance/"profiles/TTW - VR"
host_version=os.environ.get("RBR_LAB_TTWVR", "1.2")
if host_version not in ("1.1.8", "1.1.9", "1.2"):
    raise ValueError("Lab fixtures are available for TTWVR 1.1.8, 1.1.9 and 1.2")
probe_hand={"left": 0, "right": 1}[os.environ.get("RBR_LAB_HAND", "left")]
tag="Readable Books Integration"
folder=instance/"mods"/tag
game=lab/"game"
settings=instance/"overwrite/config/TTWVRNR_test.ini"
alias=game/"Data/config/TTWVRNR_test.ini"
command_path=Path("NVSE/user_defined_functions/TTWVRNRTest/Command.txt")
automation=instance/"mods/Lockpick Test Automation"/command_path
evidence=project/"build/acceptance.txt"
log_file="ReadableBooksQA.ini"
report_path=game/"Data/config"/log_file
tracked={}
backup=None
save="Save 16   Ethan Fel  Megaton  03 25 19"
def processes():
    for p in Path("/proc").glob("[0-9]*/cmdline"):
        try:name=p.read_bytes().split(b"\0")[0].decode(errors="replace").replace("\\","/").lower()
        except OSError:continue
        if name.endswith(str(game/"FalloutNV.exe").lower()):yield int(p.parent.name)
def remember(path):
    if path not in tracked:
        tracked[path]=path.read_bytes() if path.is_file() else None
        if path == profile/"modlist.txt" and tracked[path] is not None:
            tracked[path] = b"".join(line for line in tracked[path].splitlines(keepends=True) if line.strip().lstrip(b"+-") != tag.encode())
        if backup:
            index=backup/"originals.json"
            temp=index.with_suffix(".tmp")
            temp.write_text(json.dumps({str(k):base64.b64encode(v).decode() if v is not None else None for k,v in tracked.items()}))
            temp.replace(index)
def write(path,data):
    remember(path)
    path.write_bytes(data)
def command(body):
    content=("begin Function {}\n"+body+"\nend\n").encode()
    write(automation,content)
    deployed=game/"Data"/command_path
    if deployed.exists() and not deployed.samefile(automation):write(deployed,content)
    data=("[test]\naction=101\n;"+str(time.time_ns())+"\n").encode()
    write(settings,data)
    if alias.exists() and not alias.samefile(settings):write(alias,data)
def report():
    for p in (report_path,instance/"overwrite/config"/log_file,folder/"config"/log_file):
        if p.is_file():
            cfg=configparser.ConfigParser()
            cfg.read(p,encoding="utf-8-sig")
            if cfg.has_section("qa"):return dict(cfg["qa"])
    return {}
def measure(key,expr):
    return f'SetINIFloat "qa:{key}" ({expr}) "{log_file}"'
def wait(seconds,predicate):
    until=time.monotonic()+seconds
    while time.monotonic()<until:
        r=report()
        if predicate(r):return r
        time.sleep(.25)
    raise RuntimeError("Timed out: "+str(report()))
def cmd_and_wait(body,key):
    command(body+"\n"+measure(key,"1"))
    return wait(12,lambda r:key in r)

if list(processes()) or folder.exists():raise SystemExit("Lab in use")
started=False
backup=Path(tempfile.mkdtemp(prefix="ttwvr-readable-books-"))
print("Test profile backup",backup,flush=True)
def stop_test(signum, _):
    raise SystemExit(128+signum)
signal.signal(signal.SIGTERM,stop_test)
try:
    pose_report=game/"RBRLabPose.txt"
    if not pose_report.exists(): tracked[pose_report]=None
    for name in ('modlist.txt','loadorder.txt','plugins.txt'):
        remember(profile/name)
    folder.mkdir()
    host_folder = "Tale of Two Realities 1.2 (20261201)" if host_version == "1.2" else f"Tale of Two Realities {host_version}"
    host_build = "ttwvr112-20261202" if host_version == "1.2" else "ttwvr"+host_version.replace(".", "")
    shutil.copytree(base/"local/author-headset/instance/mods"/host_folder/"NVSE",folder/"NVSE")
    shutil.copyfile(base/"local"/host_build/"TTWVR-combined.dll",folder/"NVSE/Plugins/TTWVR.dll")
    prefs=folder/"NVSE/Plugins/TTWVR/TTWVR.ini"
    prefs.write_text(prefs.read_text().replace("Ray Tracing=On","Ray Tracing=Off"))
    library_archive = os.environ.get("RBR_LAB_LIBRARY")
    if library_archive:
        with (folder/"NewVegasLibraryProject.esm").open("wb") as output:
            subprocess.run(["7z","x","-so",library_archive,"NewVegasLibraryProject.esm"],stdout=output,check=True)
    with zipfile.ZipFile(Path(os.environ.get("RBR_TEST_ZIP",project/"build/1.2.0-r1-check/both.zip"))) as z:z.extractall(folder)
    if timing := os.environ.get("RBR_LAB_TIMING_OVERLAY"):
        shutil.copytree(timing,folder,dirs_exist_ok=True)
    subprocess.run(["i686-w64-mingw32-g++","-std=c++17","-O2","-static","-shared","-s",f"-DRBR_PROBE_HAND={probe_hand}",str(project/"tests/PoseProbe.cpp"),"-o",str(folder/"NVSE/Plugins/RBRLabPose.dll")],check=True)
    (folder/"config").mkdir(exist_ok=True)
    (folder/"config"/log_file).write_text("[qa]\n")
    for path in (report_path,instance/"overwrite/config"/log_file):
        if path.exists():raise RuntimeError(f"Pre-existing QA file {path}")
    for name in ("modlist.txt","loadorder.txt","plugins.txt"):
        path=profile/name;lines=path.read_text().splitlines()
        if name=="modlist.txt":
            lines=[line for line in lines if line.lstrip("+-")!=tag]
            lines.insert(1,"+"+tag)
        else:
            if library_archive and "NewVegasLibraryProject.esm" not in lines:lines.append("NewVegasLibraryProject.esm")
            if "TTWVRReadableBooks.esp" not in lines:lines.append("TTWVRReadableBooks.esp")
        write(path,("\r\n".join(lines)+"\r\n").encode())
    command('Console "load %q'+save+'%q"')
    launcher=base/"local/lockpick-dev/beta-0.1/wrist-favourite/launch.py"
    launch_time=time.time_ns()
    subprocess.run([sys.executable,launcher,"--allow-other-manager"],check=True)
    started=True
    until=time.monotonic()+130
    last_load=0
    while time.monotonic()<until:
        log_path=game/"nvse.log"
        log=log_path.read_text(errors="replace") if log_path.is_file() and log_path.stat().st_mtime_ns>launch_time else ""
        if list(processes()) and "RBR" in log and "DoLoadGameHook: "+save in log:
            time.sleep(2)
            break
        if list(processes()) and "RBR" in log and time.monotonic()-last_load>10:
            command('Console "load %q'+save+'%q"')
            last_load=time.monotonic()
        time.sleep(.4)
    else:raise RuntimeError("Could not load isolated save")
    # Dismiss any first-load notification before using inventory.
    for attempt in range(16):
        status=cmd_and_wait('if GetActiveMenuMode == 1001\nClickMenuButton "MessageMenu/NOGLOW_BRANCH/MM_MainRect/MM_ButtonList/MM_Button:0" 1\nTapButton 4096\nendif\n'+measure("mode","GetActiveMenuMode"),f"dismiss{attempt}")
        time.sleep(.5)
        if int(float(status["mode"])) in (0,1004):break
    else:raise RuntimeError("Unexpected modal menu "+str(status))
    catalog_scripts=(game/"nvse.log").read_text(errors="replace")
    failures=[s for s in catalog_scripts.splitlines() if "ailed to precompile" in s and "RBR" in s]
    assert not failures, failures
    from world_trial import prepare_and_verify
    prepare_and_verify(lab, profile, project, cmd_and_wait, measure, report, write)
finally:
    if started:
        command('Console "qqq"')
        for _ in range(40):
            if not list(processes()):break
            time.sleep(.3)
        for pid in processes():os.kill(pid,15)
        for _ in range(30):
            if not list(processes()):break
            time.sleep(.3)
    for path,original in reversed(tracked.items()):
        if original is None:path.unlink(missing_ok=True)
        elif path.parent.is_dir():path.write_bytes(original)
    for p in (instance/"overwrite/config"/log_file,report_path):
        if started:p.unlink(missing_ok=True)
    if folder.exists():shutil.rmtree(folder)
    for _ in range(60):
        busy=False
        for proc in Path('/proc').glob('[0-9]*/cmdline'):
            try: argv=proc.read_bytes().split(b'\0')
            except OSError: continue
            if argv[0].endswith((b'/fluorine-manager', b'/ModOrganizer-core')) and str(instance).encode() in argv:busy=True
        if not busy:break
        time.sleep(.2)
    for name in ("modlist.txt","loadorder.txt","plugins.txt"):
        path=profile/name
        if path in tracked:path.write_bytes(tracked[path])
