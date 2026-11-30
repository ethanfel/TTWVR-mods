"""Create a separate native save, reload it, then exercise TTWVR's real grab slots."""
import os
import shutil
import time
from pathlib import Path

NAME="Readable Books - Megaton Book Table"
STOCK=("BookSkillScience","BookSkillScience","BookSkillRepair","PrewarBook")

def prepare_and_verify(lab, profile, project, cmd, measure, report, write):
    src=[profile/"saves"/(NAME+suffix) for suffix in (".fos",".nvse")]
    if any(p.exists() for p in src):
        raise RuntimeError("Test save name already exists in the lab")
    out=project/"build"/("world-test-library" if os.environ.get("RBR_LAB_LIBRARY") else "world-test")
    out.mkdir(exist_ok=True)
    try:
        if os.environ.get("RBR_LAB_ROBCO"):
            from world_contact import exercise
            cmd('Console "coc RobCoFactory02"', 'robcojump')
            time.sleep(3)
            # Bring the existing office copy to a table within reach of the simulated controllers.
            body = ['ref book', 'ref form', 'ref cell', 'ref table', 'float x', 'float y', 'float z',
                    'let book := GetFormFromMod "Fallout3.esm" "1B789"',
                    'let form := GetFormFromMod "FalloutNV.esm" "C5D24"',
                    measure('robcomatch', 'book.GetBaseObject == form'),
                    measure('samecell', 'book.GetParentCell == player.GetParentCell'),
                    'let cell := player.GetParentCell', 'player.SetAngle Z 0',
                    'let x := player.GetPos X', 'let y := player.GetPos Y + 64',
                    'let z := player.GetPos Z + 1', 'let table := PlaceAtCell 000F21B3 1 cell x y z',
                    'book.MoveTo player 0 54 63', 'player.AuxVarSetRef "_RBRTrial1" book']
            status = cmd('\n'.join(body), 'robcoref')
            assert status['robcomatch']=='1' and status['samecell']=='1', status
            print('Verified RobCo placed book 01B789, base 0C5D24',flush=True)
            exercise(lab,project,cmd,measure,report,write,library=True)
            return
        if os.environ.get("RBR_LAB_SHELF"):
            from world_contact import exercise
            for p in src:shutil.copy2(project/"build"/"world-test"/p.name,p)
            cmd('Console "load %q'+NAME+'%q"','loadshelffixture')
            for _ in range(40):
                if ('DoLoadGameHook: '+NAME) in (lab/'game/nvse.log').read_text(errors='replace'):break
                time.sleep(.5)
            else:raise RuntimeError("The shelf test save did not load")
            time.sleep(2)
            body=['ref book','ref form','let book := player.AuxVarGetRef "_RBRTrial3"',
                  'let form := GetFormFromMod "FalloutNV.esm" "943F2"',
                  measure('stockbook','book.GetBaseObject == form')]
            # The original pre-war book is on the right side of the test table.
            if os.environ.get("RBR_LAB_HAND", "left") == "left":
                body = ['ref old','float x','float y','float z'] + body + [
                    'let old := player.AuxVarGetRef "_RBRTrial1"',
                    'let x := old.GetPos X','let y := old.GetPos Y','let z := old.GetPos Z',
                    'old.Disable','book.SetPos X x','book.SetPos Y y','book.SetPos Z z']
            body.append('player.AuxVarSetRef "_RBRTrial1" book')
            assert cmd('\n'.join(body),'shelftitle')['stockbook']=='1'
            exercise(lab,project,cmd,measure,report,write,library=True)
            return
        setup=['ref table','ref book','ref cell','float x','float y','float z','float xx','float yy','float zz',
               'player.SetAngle Z 0','let cell := player.GetParentCell','let x := player.GetPos X',
               'let y := player.GetPos Y','let z := player.GetPos Z','let yy := y + 65','let zz := z + 1',
               'let table := PlaceAtCell 000F21B3 1 cell x yy zz','let yy := y + 54','let zz := z + 62']
        for i,(form,dx) in enumerate(zip(STOCK,(-42,-15,12,39))):
            setup.extend([f'let xx := x + ({dx})', f'let book := PlaceAtCell {form} 1 cell xx yy zz',
                          f'player.AuxVarSetRef "_RBRTrial{i}" book'])
        setup.append('player.AuxVarSetRef "_RBRTrialTable" table')
        cmd('\n'.join(setup),'table')
        time.sleep(2)
        def bench(key):
            line=['ref book','ref table','let table := player.AuxVarGetRef "_RBRTrialTable"',measure('tablez','table.GetPos Z'),measure('playerz','player.GetPos Z'),measure('py','player.GetPos Y'),measure('px','player.GetPos X'),measure('skill','player.GetAV Science')]
            for i,form in enumerate(STOCK):
                line += [f'let book := player.AuxVarGetRef "_RBRTrial{i}"',measure(f'base{i}',f'book.GetBaseObject == {form}'),measure(f'height{i}','book.GetPos Z'),measure(f'x{i}','book.GetPos X'),measure(f'y{i}','book.GetPos Y')]
            r=cmd('\n'.join(line),key)
            assert all(r[f'base{i}']=='1' for i in range(4)),r
            assert all(48<float(r[f'height{i}'])-float(r['tablez'])<66 for i in range(4)),r
            return r
        r=bench('before')
        print('Four world books on the table',r,flush=True)
        cmd('Console "save %q'+NAME+'%q"','saveissued')
        limit=time.monotonic()+25
        while not all(p.is_file() and p.stat().st_size>100 for p in src):
            if time.monotonic()>limit:raise RuntimeError(f"Missing native save pair at {src}")
            time.sleep(.25)
        time.sleep(1.2)
        for p in src:shutil.copy2(p,out/p.name)
        cmd('Console "load %q'+NAME+'%q"','loadissued')
        time.sleep(3)
        for n in range(15):
            if ('DoLoadGameHook: '+NAME) in (lab/'game/nvse.log').read_text(errors='replace'):break
            time.sleep(.5)
        else:raise RuntimeError("New native save did not finish loading")
        r=bench('after')
        print('VERIFIED save reloaded with all four original world references',flush=True)
        (out/'reload.txt').write_text(str(r))
        if os.environ.get("RBR_LAB_LIBRARY"):
            from world_contact import exercise
            for index, form_id in enumerate(("8F61","3414")):
                if index:
                    cmd('Console "load %q'+NAME+'%q"', "freshforlibrary")
                    time.sleep(4)
                place = ['ref book','ref old','ref cell','ref form','float x','float y','float z',
                         'let cell := player.GetParentCell','let old := player.AuxVarGetRef "_RBRTrial1"',
                         'old.Disable',f'let form := GetFormFromMod "NewVegasLibraryProject.esm" "{form_id}"',
                         f'let x := {r["x1"]}',f'let y := {r["y1"]}',f'let z := {float(r["height1"])+2}',
                         'let book := PlaceAtCell form 1 cell x y z','player.AuxVarSetRef "_RBRTrial1" book',
                         measure('librarypresent','book.GetBaseObject == form')]
                check=cmd('\n'.join(place),f"edition{index}")
                assert check["librarypresent"]=="1",check
                exercise(lab,project,cmd,measure,report,write,library=True)
                print("Verified Library Project physical form",form_id,flush=True)
            return
        awards=['ref first','ref other','int granted','let first := player.AuxVarGetRef "_RBRTrial0"','let other := player.AuxVarGetRef "_RBRTrial1"',measure('baseline','player.GetAV Science')]
        for key,copy in [('first','first'),('again','first'),('other','other')]:
            awards.extend([f'let granted := Call (CompileScript "RBR/Finish.txt") {copy} 1',measure(key+'gave','granted'),measure(key+'skill','player.GetAV Science')])
        awards.append(measure('chime','IsSoundPlaying UIPopUpExperienceUp'))
        awards.append(measure('backpack','player.GetItemCount BookSkillScience'))
        points=cmd('\n'.join(awards),'awardcheck')
        assert [points[k+'gave'] for k in ('first','again','other')]==['1','0','1'],points
        assert float(points['firstskill'])>float(points['baseline']) and points['firstskill']==points['againskill'] and float(points['otherskill'])>float(points['againskill']),points
        assert points['chime']=='1',points
        print('Native skill cue playing:',points['chime'],flush=True)
        print('Verified native skill rewards on world references',*[points[k] for k in ('baseline','firstskill','againskill','otherskill')],flush=True)
        sounds = ((1, "NPCHumanTestPaperReviewB"), (2, "NPCHumanTestPaperReviewA"),
                  (1, "NPCHumanTestPaperReviewA"), (0, "NPCHumanTestPaperDropOff"))
        for index, (page, sound) in enumerate(sounds):
            script = ['ref book', 'let book := player.AuxVarGetRef "_RBRTrial0"']
            if index == 0:
                script.extend([r'AttachModel book 3 "RBR\World1.nif"', 'player.AuxVarSetFlt "*_RBRSlot" 1', 'player.AuxVarSetFlt "*_RBRLast" 5'])
            script += [f'Call (CompileScript "RBR/Show.txt") book {page}',
                       measure("paper", f"IsSoundPlaying {sound}"),
                       measure("oldcue", "IsSoundPlaying OBJBookSpecialPageTurn")]
            result = cmd("\n".join(script), f"handling{index}")
            # The 3D audio manager can register the playback on the following frame.
            if result["paper"] == "0":
                poll = [measure("paper", f"IsSoundPlaying {sound}"),
                        measure("oldcue", "IsSoundPlaying OBJBookSpecialPageTurn"),
                        measure("showpage", 'player.AuxVarGetFlt "*_RBRPage"')]
                result = cmd("\n".join(poll), f"playing{index}")
            assert result["paper"] == "1" and result["oldcue"] == "0", (sound, result)
            time.sleep(1.4)
        print("Verified paper sounds on open, both page directions, and close", flush=True)
        repair=['ref item','int award','let item := player.AuxVarGetRef "_RBRTrial2"',
                'Call (CompileScript "RBR/Close.txt")',
                'Call (CompileScript "RBR/World.txt") item 2 0 0 2 3 0',measure('repairbefore','player.GetAV Repair')]
        for spread in (1,2,3):
            repair += [f'Call (CompileScript "RBR/Show.txt") item {spread}',
                       f'Call (CompileScript "RBR/Animate.txt") item {spread} 1',
                       'player.AuxVarSetFlt "*_RBRTime" 1.8',
                       'let award := Call (CompileScript "RBR/World.txt") item 2 0 0 2 3 0',
                       measure(f'repairread{spread}', 'item.AuxVarGetFlt "_RBRFinished"'),
                       measure(f'repairvisible{spread}', 'item.GetNifFlag "RBRRight1" 0')]
        repair += [measure('repairafter','player.GetAV Repair'),measure('repaircount','player.AuxVarGetFlt "*_RBRLast"'),
                   'Call (CompileScript "RBR/Close.txt")']
        result=cmd('\n'.join(repair),'repairfinal')
        assert result['repaircount']=='3' and [result[f'repairread{i}'] for i in (1,2,3)]==['0','0','1'],result
        assert all(result[f'repairvisible{i}']=='0' for i in (1,2,3)) and float(result['repairafter'])>float(result['repairbefore']),result
        print('Verified Repair award on the third spread',flush=True)
        cmd('Console "load %q'+NAME+'%q"','freshforgrip')
        time.sleep(4)
        # Additional checks operate on this throwaway loaded session.
        from world_contact import exercise
        exercise(lab, project, cmd, measure, report, write)
    finally:
        for path in src:path.unlink(missing_ok=True)
