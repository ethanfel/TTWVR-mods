"""Drive the real TTWVR grab, paper corners and release with simulated controllers."""
import time
import subprocess
import os
import numpy as np

def exercise(lab,project,cmd,measure,report,write,library=False):
    stream=lab/'state/controller-input.txt'
    write(stream,stream.read_bytes())
    state=stream.read_text().split()
    state[0]='0'
    pos=np.array([[float(x) for x in state[1:4]],[float(x) for x in state[4:7]]])
    right_holder=os.environ.get("RBR_LAB_HAND", "left") == "right"
    seq=time.monotonic_ns()
    pos[:]=[[-.34,1.32,-.39],[.26,1.3,-.38]]
    def send(flags=None,pause=.18):
        if flags is not None:state[0]=str(flags)
        # The pose solver uses the holding hand first. Mirror into physical controller order.
        actual=pos[::-1]*[-1,1,1] if right_holder else pos
        state[1:7]=[f'{x:.5f}' for x in actual.flat]
        update=stream.with_suffix('.rbr-tmp')
        update.write_text(' '.join(state))
        update.replace(stream)
        time.sleep(pause)
    def sample(hand,marker):
        nonlocal seq
        seq+=1
        if right_holder:
            bone='Bip01 L Finger12' if hand else 'Bip01 R Hand'
        else:
            bone='Bip01 R Finger12' if hand else 'Bip01 L Hand'
        b=['ref book','array_var tip','array_var point','let book := player.AuxVarGetRef "_RBRTrial1"',f'let tip := player.GetNifTrans "{bone}" 1 1']
        if marker:b.append(f'let point := book.GetNifTrans "{marker}" 1')
        for i,ax in enumerate('XYZ'):
            b += [measure('tip'+ax,f'tip[{i}]'),measure('point'+ax,f'point[{i}]' if marker else f'book.GetPos {ax}')]
        for k,ex in [('own','(player.AuxVarGetRef "*_RBRWorld") == book'),('page','player.AuxVarGetFlt "*_RBRPage"'),('learn','book.AuxVarGetFlt "_RBRFinished"'),('science','player.GetAV Science'),('copies','player.GetItemCount BookSkillScience'),('edition','book.GetBaseObject == RBRRead1'),('closedhidden','book.GetNifFlag "BookofScience:0" 0'),('bindinghidden','book.GetNifFlag "RBRBinding" 0'),('leftone','book.GetNifFlag "RBRLeft1" 0'),('righttwo','book.GetNifFlag "RBRRight1" 0'),('lastspread','player.AuxVarGetFlt "*_RBRLast"'),('finalhidden','book.GetNifFlag "RBRRight1" 0'),('hasmark','ModelHasBlock book "RBRReadTop"'),('covermarkhidden','book.GetNifFlag "RBRReadSlip" 0'),('pagemarkhidden','book.GetNifFlag "RBROpenRead" 0')]:
            if library and k in ('edition','copies'):continue
            b += [measure(k,ex)]
        for attempt in range(3):
            r=cmd('\n'.join(b),f'sample{seq}x{attempt}')
            if all(side+ax in r for side in ('point','tip') for ax in 'xyz'):
                break
            time.sleep(.12)
        else:
            raise RuntimeError(f"Missing pose fields for {bone}, {marker}: {r}")
        delta=np.array([float(r['point'+ax.lower()])-float(r['tip'+ax.lower()]) for ax in 'XYZ'])
        return delta,r
    def jacobian(h,marker):
        d,_=sample(h,marker)
        columns=[]
        for i in range(3):
            pos[h,i]+=.10;send()
            x,_=sample(h,marker)
            pos[h,i]-=.10;send()
            columns.append((d-x)/.10)
        j=np.array(columns).T
        print('Controller response',h,j.tolist(),flush=True)
        if abs(np.linalg.det(j))<100:raise RuntimeError('Controller tracking unavailable')
        return j
    def approach(h,m,j,stop,offset=None):
        for _ in range(12):
            delta,r=sample(h,m)
            if m and r['own']!='1':raise RuntimeError('Native grab ended during reach: '+str(r))
            if stop(r,delta):return r
            if offset is not None:delta+=offset
            shift=np.linalg.solve(j,delta)
            pos[h]+=np.clip(shift,-.32,.32)
            send()
        raise RuntimeError(f'Unreached {m}: {pos}, {delta}, {r}')
    send(0)
    _,start=sample(0,None)
    # Suspend the test book at the palm so the virtual operator can reach it.
    native=(lab/'game/RBRLabPose.txt')
    coords=native.read_text().split()[:3]
    center=' '.join(coords)
    print('Native right pickup point' if right_holder else 'Native left pickup point',center,flush=True)
    # Use the same saved table and physical copy that the player will use.
    def gap():
        _,s=sample(0,None)
        world=np.array([float(s[i]) for i in ('pointx','pointy','pointz')])
        return world-np.array(list(map(float,native.read_text().split()[:3])))
    columns=[]
    basegap=gap()
    for i in range(3):
        pos[0,i]+=.09;send()
        delta=gap()
        pos[0,i]-=.09;send()
        columns.append((basegap-delta)/.09)
    basis=np.array(columns).T
    assert abs(np.linalg.det(basis))>100,basis
    grip, trigger = (16,2) if right_holder else (8,1)
    for _ in range(14):
        error=gap()
        distance=np.linalg.norm(error)
        print('Native hand to saved book',error.round(1),flush=True)
        if distance < 3:
            break
        pos[0]+=np.clip(np.linalg.solve(basis,error),-.18,.18)
        # Close the hand as it reaches the book, before an open palm can knock it off the table.
        if distance < 20:
            send(grip, pause=.07)
            _,r=sample(0,None)
            if r['own']=='1':
                break
            send(0)
        else:
            send()
    _,r=sample(0,None)
    if r['own']!='1':
        for flags in (grip,trigger,grip|trigger,grip,grip|trigger):
            send(0);send(flags);time.sleep(.3)
            _,r=sample(0,None)
            print('Native grab probe',flags,r['own'],native.read_text(),flush=True)
            if r['own']=='1':break
    assert r['own']=='1',r
    print('Native grip attached the reader to the world book',flush=True)
    # Lift the book from the table and bring it to the midline for reading.
    begin=pos[0].copy()
    for t in np.linspace(0,1,24):
        pos[0]=begin*(1-t)+np.array([-.025,1.43,-.29])*t
        send()
    print('Lifted world book to chest for reading',flush=True)
    pos[1]=(.32,1.24,-.41);send()
    right=jacobian(1,'RBRCoverTap')
    def turn(marker,page):
        pos[1]=(.36,1.25,-.46);send()
        time.sleep(1.8)
        return approach(1,marker,right,lambda r,d:int(float(r['page']))==page)
    turn('RBRCoverTap',1)
    time.sleep(.55)
    _,opened=sample(1,'RBRNext')
    if library:
        status=cmd(measure("storyslot",'player.AuxVarGetFlt "*_RBRSlot"'),f"story{seq}")
        slot=int(status["storyslot"])
        assert opened['page']=='1' and opened['bindinghidden']=='0' and slot>=100000,(opened,slot)
        def story_page(n):
            for _ in range(15):
                paths=native.read_text().lower().replace(chr(92),'/').split()[-2:]
                if len(paths)==2 and all(p.endswith(f'/print/{slot}_{n}.dds') for p in paths):return
                time.sleep(.1)
            raise AssertionError((slot,n,paths))
        story_page(1)
        if int(opened['lastspread'])>1:
            turn('RBRNext',2)
            time.sleep(.6)
            story_page(2)
        print("Library pages bound to both rendered leaves",slot,opened["lastspread"],flush=True)
        send(0)
        time.sleep(.5)
        _,dropped=sample(0,None)
        assert dropped['own']=='0' and dropped['science']==start['science'],dropped
        return
    def check_texture(spread):
        for _ in range(15):
            paths=native.read_text().lower().replace(chr(92),'/').split()[-2:]
            if len(paths)==2 and all(p.endswith(f'/print/1_{spread}.dds') for p in paths):return
            time.sleep(.1)
        raise AssertionError(('Rendered page textures',paths,spread))
    check_texture(1)
    assert opened['closedhidden']=='1' and opened['bindinghidden']=='0' and opened['leftone']=='0',opened
    if os.environ.get('RBR_LAB_PHOTO') == '1':
        from PIL import Image
        env=dict(os.environ,DISPLAY=':2')
        window=subprocess.check_output(['xdotool','search','--name','Fallout'],env=env).decode().splitlines()[-1]
        # Photograph the spread after withdrawing the page-turning hand.
        resting=pos.copy()
        pos[1]=(.48,1.05,-.22)
        for t in np.linspace(0,1,9):
            pos[0]=resting[0]*(1-t)+np.array([-.01,1.54,-.46])*t
            send(pause=.045)
        for degrees in (0,-50,50):
            half=np.radians(degrees)/2
            sin,cos=np.sin(half),np.cos(half)
            state[7:11]=[str(v) for v in (.966*sin,.259*cos,-.259*sin,.966*cos)]
            send(pause=.45)
            screenshot=project/f'build/open-book-r3-{degrees}.jpg'
            subprocess.run(['import','-display',':2','-window',window,str(screenshot)],env=env,timeout=8,check=True)
            with Image.open(screenshot) as frame:
                frame.thumbnail((1200,900))
                frame.save(screenshot,quality=90)
        return
    last=int(opened['lastspread'])
    assert last==5,opened
    turn('RBRNext',2)
    turn('RBRNext',3)
    turn('RBRPrevious',2)
    time.sleep(1.8)
    _,middle=sample(1,'RBRNext')
    check_texture(2)
    assert middle['learn']=='0' and middle['science']==start['science'] and middle['righttwo']=='0',middle
    for spread in range(3,last+1):turn('RBRNext',spread)
    time.sleep(2.1)
    _,r=sample(1,'RBRNext')
    check_texture(last)
    assert int(r['page'])==last and r['finalhidden']=='0' and r['pagemarkhidden']=='0' and r['hasmark']=='1' and r['covermarkhidden']=='1',r
    turn('RBRNext',0)
    time.sleep(.55)
    _,closed=sample(0,None)
    assert closed['closedhidden']=='0' and closed['bindinghidden']=='1' and closed['covermarkhidden']=='0',closed
    assert r['learn']=='1' and r['edition']=='1' and float(r['science'])>float(start['science']),r
    assert r['copies']==start['copies'],r
    print('World skill book finished without adding a book to inventory',flush=True)
    turn('RBRCoverTap',1)
    for spread in range(2,last+1):turn('RBRNext',spread)
    r2=turn('RBRNext',0)
    assert r2['science']==r['science'],r2
    before=np.array([float(r2[k]) for k in ('pointx','pointy')])
    for _ in range(7):
        pos[0,0]+=.04
        send(pause=.022)
    pos[0,0]+=.045
    send(0)
    time.sleep(.75)
    _,r3=sample(0,None)
    after=np.array([float(r3[k]) for k in ('pointx','pointy')])
    travel=float(np.linalg.norm(after-before))
    assert r3['own']=='0' and r3['copies']==start['copies'] and r3['edition']=='1',r3
    assert travel>10,travel
    print('Verified same copy reread and native throw; skill',start['science'],r['science'],r2['science'],'horizontal travel',round(travel,1),flush=True)
    name='RBR QA - Spent World Reference'
    saves=lab/'instance/profiles/TTW - VR/saves'
    files=[saves/(name+suffix) for suffix in ('.fos','.nvse')]
    assert not any(p.exists() for p in files)
    try:
        cmd('Console "save %q'+name+'%q"',f'postsave{seq}')
        for _ in range(40):
            if all(p.exists() and p.stat().st_size>100 for p in files):break
            time.sleep(.25)
        assert all(p.exists() and p.stat().st_size>100 for p in files)
        cmd('Console "load %q'+name+'%q"',f'postload{seq}')
        time.sleep(4)
        _,r4=sample(0,None)
        assert r4['edition']=='1' and r4['learn']=='1' and r4['science']==r2['science'] and r4['copies']==start['copies'],r4
        assert r4['hasmark']=='1' and r4['covermarkhidden']=='0',r4
        print('Verified thrown edition and one-time reward after save/reload',flush=True)
    finally:
        for p in files:p.unlink(missing_ok=True)
