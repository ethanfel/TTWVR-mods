"""Run the integration test in the existing private Monado lab.

Set FIELD_LIGHTS_LOCAL to the lab's parent directory for a separate worktree.
FIELD_LIGHTS_LAB_LAUNCHER selects a launcher with simulated Touch controllers.
"""
import os, re, shutil, subprocess, sys, tempfile, time
from pathlib import Path

project=Path(__file__).resolve().parents[1]
local=Path(os.environ.get('FIELD_LIGHTS_LOCAL',project.parents[2]/'local'))
lab=local/'lockpick-lab'
instance=lab/'instance'
profile=instance/'profiles/TTW - VR'
optics=os.environ.get('FIELD_LIGHTS_BEAM_ONLY')=='optics'
spot=optics or os.environ.get('FIELD_LIGHTS_BEAM_ONLY')=='spot'
spot_tags=('optdark','optpair','optbare','optface','optaway','optback') if optics else ('sptfront','sptaway')
door=os.environ.get('FIELD_LIGHTS_BEAM_ONLY') in ('door','spot','optics')
tag='Field Lights Runtime Acceptance'
automation=instance/'mods/Lockpick Test Automation/NVSE/user_defined_functions/TTWVRNRTest/Command.txt'
control=instance/'overwrite/config/TTWVRNR_test.ini'
folder=instance/'mods'/tag
def games():
    expected=str(lab/'game/FalloutNV.exe').lower()
    for path in Path('/proc').glob('[0-9]*/cmdline'):
        try:
            cmd=path.read_bytes().split(b"\0",1)[0].decode(errors='replace').lower().replace(chr(92),'/')
            if cmd.endswith(expected):yield int(path.parent.name)
        except OSError:pass
if list(games()):sys.exit('Game already running; lab left intact.')
if folder.exists():sys.exit('Another runtime test already owns this folder')
backup={path:path.read_bytes() for path in [profile/'modlist.txt',profile/'loadorder.txt',profile/'plugins.txt',automation,control]}
evidence=Path(tempfile.mkdtemp(prefix='field-lights-game-'))
print('evidence',evidence,flush=True)
glog=lab/'game/TTWVRFieldLights.log'
offset=glog.stat().st_size if glog.exists() else 0
def action(n):
    text='[test]\naction='+str(n)+'\n'+';'+'x'*(74+int(time.monotonic()*10)%200)+'\n'
    control.write_text(text)
    active=lab/'game/Data/config/TTWVRNR_test.ini'
    if active.is_file() and not active.samefile(control):active.write_text(text)
def launch():
    shutil.copytree(local/'author-headset/instance/mods/Tale of Two Realities 1.2 (20261201)/NVSE',folder/'NVSE')
    shutil.copytree(project/'build/Data',folder,dirs_exist_ok=True)
    if optics:
        subprocess.run([local/'lockpick-dev/asset-env/bin/python', project/'tests/optics_fixture.py', folder/'meshes/FieldLights'],check=True)
    plugins=folder/'NVSE/Plugins'
    # The first Proton DXR pipeline build can take longer than TTWVR's
    # native Windows startup timeout. Extend only the lab copy.
    host=bytearray((local/'ttwvr112-20261202/TTWVR-combined.dll').read_bytes())
    timeout=0x617268
    assert host[timeout:timeout+7]==bytes.fromhex('3d 30 75 00 00 76 0d')
    host[timeout+1:timeout+5]=(120000).to_bytes(4,'little')
    (plugins/'TTWVR.dll').write_bytes(host)
    shutil.copyfile(project/'build/field-lights-smoke.dll',plugins/'TTWVRFieldLights.dll')
    (plugins/'TTWVRFieldLights.ini').write_text('[Testing]\nGiveKit=1\nDiagnostics=1\nBeamOnly='+str(int(bool(os.environ.get('FIELD_LIGHTS_BEAM_ONLY'))))+'\nDoor='+str(int(door))+'\nSpotProbe='+str(2 if optics else int(spot))+'\n')
    vr=plugins/'TTWVR/TTWVR.ini'
    vr.write_text(re.sub(r'(?m)^Resolution=.*$', 'Resolution=75%',vr.read_text().replace('Ray Tracing=Off','Ray Tracing=On')))
    assert 'Ray Tracing=On' in vr.read_text()
    if os.environ.get('FIELD_LIGHTS_BEAM_ONLY'):vr.write_text(vr.read_text().replace('Full Body=On','Full Body=Off'))
    mod=profile/'modlist.txt';lines=mod.read_text().splitlines()
    lines[1:1]=['+'+tag];lines=[s.replace('-Lockpick Test Automation','+Lockpick Test Automation').replace('+Physical Lockpicking Test Stage','-Physical Lockpicking Test Stage').replace('+Physical Lockpicking Prototype','-Physical Lockpicking Prototype') for s in lines]
    mod.write_bytes(('\r\n'.join(lines)+'\r\n').encode())
    for p in [profile/'plugins.txt',profile/'loadorder.txt']:
        lines=[s for s in p.read_text().splitlines() if s not in ('TTWVRLockStage.esp','TTWVRLockKit.esp')]
        p.write_bytes(('\r\n'.join(lines+['TTWVRFieldLights.esp','TTWVRFieldLightsInteriors.esp'])+'\r\n').encode())
    name='Save 56   Ethan Fel  My Megaton House  10 32 50' if os.environ.get('FIELD_LIGHTS_BEAM_ONLY') not in (None,'exterior','door','spot','optics') else 'Save 16   Ethan Fel  Megaton  03 25 19'
    automation.write_text(f'begin Function {{}}\n Console "load %q{name}%q"\nend\n')
    action(100)
    subprocess.run([sys.executable, os.environ.get('FIELD_LIGHTS_LAB_LAUNCHER',str(lab/'launch.py')),'--allow-other-manager'],check=True)
def output():
    if not glog.exists():return ''
    return glog.read_bytes()[offset:].decode(errors='replace')
try:
    launch()
    until=time.monotonic()+340
    testName='FieldLightsQA'+str(os.getpid())
    saved=False;reloaded=False;cave=False
    def run_script(body):
        automation.write_text('begin Function {}\n '+body+'\nend\n')
        active=lab/'game/Data/NVSE/user_defined_functions/TTWVRNRTest/Command.txt'
        if active.is_file() and not active.samefile(automation):active.write_bytes(automation.read_bytes())
        action(101)
    def command(body):
        run_script('Console "'+body+'"')
    docs=lab/'compat-cachyos/pfx/drive_c/users/steamuser/Documents/My Games/FalloutNV'
    cmdfile=docs/'NVVR-cmd.txt'
    savedCmd=cmdfile.read_bytes() if cmdfile.exists() else None
    # Only files produced during this run can satisfy capture checks.
    capture_start=time.time()
    tags=set()
    def rtcommand(tag,body):
        if tag not in tags:
            cmdfile.write_text(body+'\n')
            tags.add(tag)
    dumpedAt=0.
    dismissed=0
    while time.monotonic()<until:
        s=output()
        if any(x in s for x in ('smoke PASS','smoke FAIL','inactive')) or re.search(r'\bready=0\b',s):break
        # A stock startup notification can open after the first loaded frame.
        if 'smoke RT_DARK' not in s and 'smoke phase=0' not in s and 'play=0' in s[-160:] and time.monotonic()-dismissed>3:
            run_script('if GetActiveMenuMode == 1001\n  ClickMenuButton "MessageMenu/NOGLOW_BRANCH/MM_MainRect/MM_ButtonList/MM_Button:0" 1\n  TapButton 4096\n endif');dismissed=time.monotonic()
        if 'smoke WAIT_DOOR' in s and 'door' not in tags:
            command("player.MoveTo 06003B39 -75 10 0")
            tags.add('door')
        for tag in spot_tags:
            if 'smoke '+tag not in s:continue
            if tag not in tags:rtcommand(tag,'rt shot '+tag)
            elif (docs/('NVVR-rtshot-'+tag+'-F.raw')).is_file():rtcommand(tag+'lamp','rt lampdump '+tag+'lamp')
        if 'smoke RT_FLARE' in s:
            if 'flare' not in tags:rtcommand('flare','rt shot flflare')
            elif (docs/'NVVR-rtshot-flflare-F.raw').exists():rtcommand('flare_lamps','rt lampdump flfuselight')
        if 'smoke RT_DARK' in s:rtcommand('dark','rt shot fldark')
        if 'smoke RT_BRIGHT' in s:
            if 'bright' not in tags:
                rtcommand('bright','rt shot flbright');dumpedAt=time.monotonic()+3
            elif time.monotonic()>dumpedAt:
                rtcommand('lamps','rt lampdump flbeam')
                # Wait for the previous capture to land before using the single command slot.
                if (docs/'NVVR-rtshot-flbright-F.raw').exists() and (docs/'NVVR-rtlamps-flbeam.txt').exists():
                    rtcommand('repeat1','rt shot flrepeat1')
                if (docs/'NVVR-rtshot-flrepeat1-F.raw').exists() and time.monotonic()>dumpedAt+2:
                    rtcommand('repeat2','rt shot flrepeat2')
        if 'smoke WAIT_SAVE' in s:
            saves=profile/'saves'
            if not saved:
                command('save '+testName);saved=True
            elif not reloaded and all((saves/(testName+ext)).is_file() for ext in ('.fos','.nvse')):
                time.sleep(1);command('load '+testName);reloaded=True
        if 'smoke WAIT_CAVE' in s and not cave:
            command('player.MoveTo 0015315F -200 280 -46');cave=True
        time.sleep(.5)
    s=output()
    (evidence/'runtime.log').write_text(s)
    print(s[-3200:],flush=True)
    if not s:print('No integration log. Check the private game/plugin logs.',flush=True)
    command('qqq')
    for _ in range(25):
        if not list(games()):break
        time.sleep(.5)
    for pid in games():
        os.kill(pid,15)
    for _ in range(20):
        if not list(games()):break
        time.sleep(.3)
    rt_log=lab/'compat-cachyos/pfx/drive_c/users/steamuser/Documents/My Games/FalloutNV/TTWVR.log'
    rt=rt_log.read_text(errors='replace') if rt_log.exists() else ''
    (evidence/'ttwvr.log').write_text(rt)
    for f in docs.glob('NVVR-rt*'):
        if f.is_file() and f.stat().st_mtime >= capture_start and any(tag in f.name for tag in ('fldark','flbright','flrepeat1','flrepeat2','flbeam','flflare','flfuselight','sptfront','sptaway',*spot_tags)):
            shutil.move(str(f),evidence/f.name)
    lines=[line for line in rt.splitlines() if '[rt]' in line and ('helper is ready' in line or 'off for this session' in line)]
    print('\n'.join(lines[-8:]),flush=True)
    if 'smoke PASS' not in s or 'the ray tracing helper is ready:' not in rt:sys.exit(1)
    if spot:
        for tag in spot_tags:
            rows=[s.split(chr(9)) for s in (evidence/f'NVVR-rtlamps-{tag}lamp.txt').read_text().splitlines()]
            submitted={r[8]:r for r in rows if r[0]=='L'}
            points={r[4]:r for r in rows if r[0]=='P'}
            if tag=='optpair':
                control=points['FLControlPoint']
                actual_spot=points['FLExplicitSpot']
                assert 'NiSpotLight' in actual_spot[3], 'Spotlight fixture did not load'
                assert control[1] in submitted, 'Control light did not reach RT'
                print('Model spotlight submitted:',actual_spot[1] in submitted)
            elif tag!='optdark':
                lamp=points['FLBeam PtLight']
                assert lamp[1] in submitted, 'Lamp absent from the RT capture'
                print(tag,'submitted',submitted[lamp[1]])
            assert (evidence/f'NVVR-rtshot-{tag}-F.raw').is_file()
    elif os.environ.get('FIELD_LIGHTS_BEAM_ONLY'):
        dump=(evidence/'NVVR-rtlamps-flbeam.txt').read_text().splitlines()
        rows=[line.split(chr(9)) for line in dump]
        submitted={row[8] for row in rows if row[0]=='L'}
        sources=[row for row in rows if row[0]=='P' and row[4] in ('FLBeam PtLight','FLSpill PtLight')]
        assert any(row[4]=='FLBeam PtLight' and row[1] in submitted for row in sources), 'RT helper did not receive the torch core'
        assert sum(row[1] in submitted for row in sources) in (2,3), 'Expected a footprint and lens spill'
        assert any(row[4]=='FLSpill PtLight' and row[1] in submitted for row in sources)
        torch=next(row for row in sources if row[4]=='FLBeam PtLight' and row[1] in submitted and float(row[8])>0)
        output=float(torch[8])
        assert 0 < output < 3.8, 'Expected distance falloff on the submitted RT light'
        print(f'RT lamp list: footprint and lens spill submitted, core fade {output:.3f}')
        if door:
            rows=[x.split(chr(9)) for x in (evidence/'NVVR-rtlamps-flfuselight.txt').read_text().splitlines()]
            points={r[1] for r in rows if r[0]=='P' and r[4]=='FLRoad PtLight'}
            assert any(r[0]=='L' and r[8] in points and float(r[4])>0 for r in rows), 'Held flare missing in DXR'
            assert (evidence/'NVVR-rtshot-flflare-F.raw').is_file()
            print('DXR received the held road flare at the Megaton door before release.')
        for label in ('fldark','flbright','flrepeat1','flrepeat2'):
            assert (evidence/f'NVVR-rtshot-{label}-F.raw').is_file()
finally:
    if 'savedCmd' in locals():
        if savedCmd is None:cmdfile.unlink(missing_ok=True)
        else:cmdfile.write_bytes(savedCmd)
    for path,data in backup.items():path.write_bytes(data)
    if folder.exists():shutil.rmtree(folder)
    if 'testName' in locals():
        for ext in ('.fos','.nvse'):
            path=profile/'saves'/(testName+ext)
            if path.exists():shutil.move(str(path),evidence/path.name)
