"""Build standalone activators and the release ZIP after build.py."""
import argparse,hashlib,json,os,shutil,subprocess
from pathlib import Path
from zipfile import ZipFile,ZIP_STORED,ZIP_DEFLATED
from sources import extract
from build import ROOT,OUT,STAGE,VERSION
def digest(p):
    with p.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()
if __name__=='__main__':
    ap=argparse.ArgumentParser();ap.add_argument('skills',type=Path);ap.add_argument('library',type=Path);ap.add_argument('--go',default='go');args=ap.parse_args()
    sources=[]
    for key,plugin,p in [('Skills','ReadBookExcerptsNV.esp',args.skills),('Library','NewVegasLibraryProject.esm',args.library)]:
        sha=digest(p)
        if sha!=json.loads((OUT/'r7-bake/sources.json').read_text())[key.lower()]:raise ValueError('The source differs from the bake')
        sources.append(dict(Name=key,Archive=sha,Plugin=plugin,PluginHash=hashlib.sha256(extract(p,key.lower())).hexdigest()))
    packs=STAGE/'Packs';metadata={p.stem:digest(p) for p in packs.glob('*.zip')}
    (packs/'manifest.json').write_text(json.dumps(dict(Output=f'TTWVR-Readable-Books-{VERSION}.zip',Packs=metadata,Sources=sources),indent=2))
    for system,name in [('linux','Activate-Linux'),('windows','Activate-Windows.exe')]:
        subprocess.run([args.go,'build','-trimpath','-ldflags=-s -w','-o',str(STAGE/name),str(ROOT/'activate.go')],env=dict(os.environ,GOOS=system,GOARCH='amd64',CGO_ENABLED='0',GOTOOLCHAIN='local'),check=True)
    (STAGE/'Activate.cmd').write_bytes(b'@echo off\r\n"%~dp0Activate-Windows.exe"\r\npause\r\n')
    (STAGE/'Sources').mkdir(exist_ok=True)
    (STAGE/'Sources'/'Put the original downloads here.txt').write_text('Place one or both original downloads here, still packed. See README.md for their Nexus links.\n')
    shutil.copyfile(ROOT/'README.md',STAGE/'README.md');shutil.copyfile(ROOT/'LICENSE',STAGE/'LICENSE')
    compiler_root=Path(subprocess.check_output([args.go,'env','GOROOT'],text=True).strip())
    shutil.copyfile(compiler_root/'LICENSE',STAGE/'Go-LICENSE.txt')
    with ZipFile(STAGE/'Source.zip','w',ZIP_DEFLATED) as z:
        for p in (list(ROOT.glob('*.py')) + [ROOT/'activate.go',ROOT/'LICENSE',ROOT/'README.md',ROOT/'BUILD.md'] +
                  list((ROOT/'NVSE').rglob('*.txt'))+list((ROOT/'src').glob('*'))+list((ROOT/'tests').glob('*.py'))+list((ROOT/'tests').glob('*.cpp'))):
            z.write(p,p.relative_to(ROOT))
    target=OUT/f'TTWVR-Readable-Books-Kit-{VERSION}.zip'
    tmp=target.with_suffix('.tmp')
    with ZipFile(tmp,'w') as z:
        for f in sorted(STAGE.rglob('*')):
            if f.is_file():z.write(f,f.relative_to(STAGE),ZIP_STORED if f.suffix=='.zip' else ZIP_DEFLATED)
    os.replace(tmp,target);print(target,flush=True)
