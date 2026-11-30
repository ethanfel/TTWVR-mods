"""Create original, mono PCM strike and flare hiss for Fallout's positional mixer."""
import math
import random
import struct
import wave
from pathlib import Path

dest=Path(__file__).resolve().parents[1]/'build/Data/sound/fx/FieldLights'
dest.mkdir(parents=True,exist_ok=True)
for name,duration in [('strike',.38),('hiss',3)]:
    rng=random.Random(name)
    samples=[]; previous=0; rate=22050
    for i in range(round(duration*rate)):
        t=i/rate
        noise=rng.uniform(-1,1)
        grit=noise-previous*.77
        previous=noise
        if name=='strike':
            level=.55*math.exp(-13*t)+.18*math.exp(-((t-.08)/.05)**2)
        else:
            level=.11+.012*math.sin(2*math.pi*t)
        samples.append(round(max(-1,min(1,grit*level))*30000))
    with wave.open(str(dest/(name+'.wav')),'wb') as audio:
        audio.setparams((1,2,rate,len(samples),'NONE','not compressed'))
        audio.writeframes(struct.pack('<'+'h'*len(samples),*samples))
