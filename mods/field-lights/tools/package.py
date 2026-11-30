import re
from pathlib import Path
from xml.etree import ElementTree as ET
from tempfile import NamedTemporaryFile
from zipfile import ZipFile, ZIP_DEFLATED
root=Path(__file__).resolve().parents[1]
plugin=(root/'src/Plugin.cpp').read_text()
host=re.search(r'constexpr char hostVersion\[\]="([0-9.]+)"',plugin)[1]
release=re.search(r'constexpr unsigned releaseNumber=(\d+);',plugin)[1]
version=f'{host}.{release}'
out=root/'build'
stage=out/'Data'
optional='TTWVRFieldLightsInteriors.esp'
files={p.relative_to(stage).as_posix():p for p in stage.rglob('*') if p.is_file() and p.name!=optional}
files['NVSE/Plugins/TTWVRFieldLights.ini']=root/'assets/NVSE/Plugins/TTWVRFieldLights.ini'
files['docs/TTWVRFieldLights/README.md']=root/'README.md'
files['docs/TTWVRFieldLights/LICENSE']=root/'LICENSE'
for label,entries in [('TTWVR-Field-Lights',files),('TTWVR-Field-Lights-Interiors',{optional:stage/optional})]:
    name=label.replace('-', ' ')
    info=ET.Element('fomod')
    ET.SubElement(info,'Name').text=name
    ET.SubElement(info,'Version').text=version
    config=ET.Element('config')
    ET.SubElement(config,'moduleName').text=name
    required=ET.SubElement(config,'requiredInstallFiles')
    for top in sorted({path.split('/')[0] for path in entries}):
        ET.SubElement(required,'file' if top in entries else 'folder',source=top,destination=top)
    metadata={'fomod/info.xml':ET.tostring(info,encoding='utf-8',xml_declaration=True),
              'fomod/ModuleConfig.xml':ET.tostring(config,encoding='utf-8',xml_declaration=True)}
    dest=out/(label+'.zip')
    with NamedTemporaryFile(dir=out,suffix='.zip',delete=False) as temporary:
        staged=Path(temporary.name)
    try:
        with ZipFile(staged,'w',ZIP_DEFLATED,compresslevel=7) as z:
            for path,src in sorted(entries.items()):z.write(src,path)
            for path,xml in metadata.items():z.writestr(path,xml)
        with ZipFile(staged) as z:assert z.testzip() is None and set(z.namelist())==set(entries)|set(metadata)
        # Replace only after the entire archive has passed validation.
        staged.replace(dest)
    finally:
        staged.unlink(missing_ok=True)
    print(dest)
