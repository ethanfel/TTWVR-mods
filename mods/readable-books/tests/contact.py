"""Move the simulated right controller to a printed corner using measured rig space."""
import time
import numpy as np

def turn(lab, write, cmd_and_wait, measure, expected_open, phase, name="RBRNext"):
    stream=lab/"state/controller-input.txt"
    seq=0
    params=stream.read_text().split()
    params[1:4]=["-0.04","1.43","-0.29"]
    hand=np.array([float(x) for x in params[4:7]])
    def move():
        params[4:7]=[str(x) for x in hand]
        write(stream," ".join(params).encode())
        time.sleep(.3)
    def sample():
        nonlocal seq
        seq+=1
        stamp=f"{phase}_{expected_open}_{seq}"
        script='array_var edge\narray_var tip\nint rig\nlet rig := 1\n'
        script+=f'let edge := player.GetNifTrans "{name}" 1 rig\nif eval !edge\n let rig := 2\n let edge := player.GetNifTrans "{name}" 1 rig\nendif\n'
        script+='let tip := player.GetNifTrans "Bip01 R Finger12" 1 rig\n'
        script+='\n'.join(measure(k,v) for k,v in (
            ("page",'player.AuxVarGetFlt "*_RBRPage"'),("holding",'player.AuxVarGetFlt "*_RBRSlot"'),
            ("readtime",'player.AuxVarGetFlt "*_RBRTime"'),("latch",'player.AuxVarGetFlt "*_RBRLatch"')))
        script+='\nif eval edge && tip\n'
        for i in range(3):
            script+=f'float direction{i}\nlet direction{i} := edge[{i}] - tip[{i}]\n'+measure(f"delta{i}",f"direction{i}")+"\n"
        script+='array_var palm\narray_var prev\nlet palm := player.GetNifTrans "Bip01 L Hand" 1 rig\nlet prev := player.GetNifTrans "RBRPrevious" 1 rig\n'
        for i in range(3):
            script+=measure(f"fromleft{i}",f"edge[{i}] - palm[{i}]")+"\n"+measure(f"width{i}",f"edge[{i}] - prev[{i}]")+"\n"
        script+='endif'
        r=cmd_and_wait(script,stamp)
        return np.array([float(r.get("delta"+str(i),0)) for i in range(3)]),int(float(r["page"])),r
    # Leave the page between touches even when two spreads have identical geometry.
    hand[:]=(.28,1.30,-.47);move()
    time.sleep(2)
    delta,page,status=sample()
    if page!=expected_open:raise RuntimeError(f"Unexpected start page {status}")
    columns=[]
    for axis in range(3):
        hand[axis]+=.10;move()
        changed,current,_=sample()
        hand[axis]-=.10;move()
        if current!=page:return
        columns.append((changed-delta)/.10)
    matrix=np.array(columns).T
    print("controller response",matrix,flush=True)
    if abs(np.linalg.det(matrix))<1:raise RuntimeError(f"Controller did not drive fingertip: {matrix}")
    for _ in range(12):
        delta,current,status=sample()
        print("reach",hand.round(2),delta.round(1),[status.get(f"fromleft{i}") for i in range(3)],flush=True)
        if current!=page:
            print(f"Fingertip turned spread {page} to {current}",flush=True)
            return
        hand-=np.clip(np.linalg.lstsq(matrix,delta,rcond=.01)[0]*.8,-.16,.16)
        hand[:]=np.clip(hand,(-.60,.85,-.75),(.7,1.95,-.10))
        move()
    raise RuntimeError(f"Could not contact {name}: {status}, controller {hand}")
