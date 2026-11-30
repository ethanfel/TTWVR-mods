"""Build the installed-item catalog and materialize the avatar's current equipped set."""
import argparse
from collections import Counter
from functools import lru_cache
import struct
import hashlib
import io
import json
from pathlib import Path, PureWindowsPath
import time

from locomotion.avatar import BodyStatus
from locomotion.trip import read_trip
from .facegen import PartFace, combined, read_face
from .gear_catalog import GameFiles, atomic_json, build_catalog, read_report, child
from .prepare_avatar import NifFormat, append_geometry, np

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT/"build"/"avatar"
SAVE_SEED = "last-outfit.json"


def fingerprint(game):
    data=[6,str(game.data),[str(r) for r in game.roots]]
    for name in game.plugins:
        p=game.loose(name)
        if not p: raise FileNotFoundError(name)
        st=p.stat();data.append((str(p),st.st_mtime_ns,st.st_size))
    return hashlib.sha256(json.dumps(data).encode()).hexdigest()


def catalog(game, build):
    signature=fingerprint(game)
    cache=build/"gear-catalog.json"
    if cache.exists():
        try:
            old = json.loads(cache.read_bytes())
        except (OSError, ValueError):
            old = {}
        if old.get("signature")==signature: return old["items"]
    items=build_catalog(game)
    atomic_json(cache,dict(signature=signature,plugins=game.plugins,items=items))
    return items


class Wardrobe:
    def __init__(self, game, items):
        self.game, self.items=game,items
        skeleton=self.nif(r"characters\_male\skeleton.nif")
        root=skeleton.roots[0]
        mats={n.name.decode(errors="replace"):np.array(n.get_transform(root).as_list())
              for n in skeleton.get_global_iterator() if isinstance(n,NifFormat.NiNode)}
        self.bind={name.removeprefix("Bip01 "):m[3,:3] for name,m in mats.items()}
        self.weapon=mats["Weapon"]
        # Mirror the mount across the player's sagittal plane. Compensate in
        # weapon-local X to keep the mesh right-handed (markings and ejection port).
        flip_x = np.diag([-1., 1., 1., 1.])
        self.left_weapon = flip_x @ self.weapon @ flip_x
        right_pivot = self.bind["R Hand"] * [-1., 1., 1.]
        self.left_weapon[3, :3] += self.bind["L Hand"] - right_pivot
        self.wrist=mats.get("Bip01 L ForeTwist", mats["Bip01 L Forearm"])

    def nif(self,path):
        nif=NifFormat.Data()
        nif.read(io.BytesIO(self.game.read("meshes\\"+path)))
        return nif

    @lru_cache(maxsize=16)
    def mesh(self, path, role, swaps, texture, tint, weights, wearing_pipboy, skin, left_weapon=False):
        out=dict(parts=[], textures={})
        append_geometry(out,self.nif(path),self.game.read,self.bind,role,
                        {(idx,name):tx for idx,name,tx in swaps},texture,tint,self.left_weapon if left_weapon else self.weapon,
                        PartFace(self.game.read, path, weights) if weights else None, self.wrist, wearing_pipboy, skin,
                        weapon_hand="L Hand" if left_weapon else "R Hand")
        if not out["parts"]: raise ValueError(f"No visible geometry in {path}")
        return out

    def assemble(self, state):
        out=dict(parts=[],textures={},equipped=[],unavailable=[])
        female=state["female"]
        sex="f" if female else "m"
        race_record = self.items.get(state.get("race"), {})
        coefficients = state.get("face_values")
        weights = combined(coefficients, race_record.get("face", {}).get(sex, {})) if coefficients is not None else ()
        wearing_pipboy = any(self.items.get(ident, {}).get("mask", 0) & (1 << 6) for ident in state["worn"])

        race = race_record.get("parts", {})
        body_skin = (race.get(f"{sex}-body-0", {}).get("texture", ""),
                     race.get(f"{sex}-body-3", {}).get("mesh", ""))
        def add(path,role,swaps=(),texture="",tint=None,skin=()):
            if not path:return False
            try:
                use_face = weights if skin or role in ("face","head","headgear","hair","hair_hat","eyes","body","skin") else ()
                piece=self.mesh(path.lower(),role,tuple(swaps),texture,tint,use_face,wearing_pipboy,skin,
                                role == "weapon" and state.get("weapon_hand", 1) == 0)
                out["parts"].extend(piece["parts"]);out["textures"].update(piece["textures"])
                return True
            except (OSError,ValueError,KeyError,TypeError,AttributeError,RuntimeError,IndexError,struct.error) as e:
                out["unavailable"].append(f"{path}: {e}")
                return False

        def texture_swaps(row, field="swaps"):
            return [(index, label, tx) for index, label, key in row.get(field, [])
                    if (tx := self.items.get(key, {}).get("diffuse"))]
        bgr = state.get("color", 0x383848)
        hair_color = ((bgr & 255) << 16) | (bgr & 0xff00) | ((bgr >> 16) & 255)
        covered=0
        worn=state["worn"] + ([state["weapon"]] if state.get("drawn") and state.get("weapon") else [])
        worn = list(dict.fromkeys(worn))
        explicit_mask = 0
        for ident in worn:
            explicit_mask |= self.items.get(ident, {}).get("mask", 0)
        for ident in worn.copy():
            group = self.items.get(ident, {}).get("addons")
            for addon in self.items.get(group, {}).get("entries", []):
                record = self.items.get(addon, {})
                if record.get("type") == "ARMA" and not record["mask"] & explicit_mask and addon not in worn:
                    worn.append(addon)
        for ident in worn:
            row=self.items.get(ident)
            if row is None:
                out["unavailable"].append(ident);continue
            typ=row["type"]
            if typ=="WEAP" and (not state["drawn"] or ident!=state["weapon"]): continue
            if typ not in ("ARMO","ARMA","WEAP"): continue
            mask=row["mask"]
            fem=female and bool(row.get("female"))
            swaps = texture_swaps(row, "female_swaps" if fem else "swaps")
            role="weapon" if typ=="WEAP" else "headgear" if mask & 0x1fe03 else "outfit"
            if typ != "WEAP" and mask == (1 << 6):
                role = "wrist"
            path = row["female"] if fem else row["mesh"]
            if typ == "WEAP":
                path = row["mod_meshes"].get(str(state.get("weapon_mods", 0)), path)
            skin = body_skin if role == "outfit" and mask & (1 << 2) else ()
            if add(path, role, swaps, skin=skin):
                out["equipped"].append(row["name"]);covered|=mask

        def racepart(group,i,fallback,role,texture=""):
            record=race.get(f"{sex}-{group}-{i}",{})
            model = record.get("mesh") or fallback
            skin = body_skin if group == "body" and i == 0 else ()
            if group == "body" and i in (1, 2):
                # Stock adult hand meshes omit the sex suffix present on the basis file.
                hand = PureWindowsPath(model)
                if hand.stem.lower() in ("lefthand", "righthand", "femalelefthand", "femalerighthand"):
                    side = "lefthand" if i == 1 else "righthand"
                    skin = (record.get("texture",""), str(hand.with_name(side + ("female" if female else "male") + ".egt")))
            return add(model, role, texture=texture or record.get("texture",""), skin=skin)
        body=r"characters\_male" + "\\" + ("female" if female else "")
        for i,(slot,joint) in enumerate(((2,"upperbody"),(3,"lefthand"),(4,"righthand"))):
            if not covered & (1<<slot):
                racepart("body",i,body+joint+".nif","body")
        if not covered & 1:
            racepart("head",0,r"characters\head\head"+("humanfemale" if female else "human")+".nif","face")
            for index in (1, 2, 3, 4, 5):
                record = race.get(f"{sex}-head-{index}", {})
                if record.get("mesh"):
                    add(record["mesh"], "head", texture=record.get("texture", ""))
            eye_tex=self.items.get(state.get("eyes"),{}).get("texture","")
            for i,side in ((6,"left"),(7,"right")):
                racepart("head",i,r"characters\head\eye"+side+"human"+("female" if female else "")+".nif","eyes",eye_tex)
            for ident in state.get("headparts", []):
                part = self.items.get(ident, {})
                add(part.get("mesh"), "head", texture_swaps(part), tint=hair_color)
        if not covered & ((1<<0)|(1<<1)):
            hair=self.items.get(state.get("hair"),{})
            if hair.get("mesh"):
                add(hair["mesh"], "hair_hat" if covered & (1<<10) else "hair",
                    texture=hair.get("texture",""), tint=hair_color)
        return out


def file_stamp(paths):
    result = []
    for path in paths:
        try:
            stat = path.stat()
            result.append((path, stat.st_mtime_ns, stat.st_size))
        except FileNotFoundError:
            result.append((path, None))
    return result


class AppearanceFeed:
    def __init__(self, report, seed, body):
        self.report, self.seed, self.body = report, seed, body
        self.trip = report.with_name("WebcamWalkTrip.tsv")
        self.face = report.with_name("WebcamWalkFace.bin")
        self.sources = (report, self.trip, self.face)
        self.startup_stamp = None
        self.cached = None
        if seed.is_file():
            snapshot = file_stamp(self.sources)
            seed_time = seed.stat().st_mtime_ns
            if all(len(entry) == 2 or entry[1] < seed_time for entry in snapshot):
                try:
                    self.cached = json.loads(seed.read_bytes())
                    self.startup_stamp = snapshot
                except ValueError:
                    if not report.is_file():
                        raise

    def current(self):
        # An offline preview can have a newer saved appearance than the game exports.
        # Hand back to the game on its first heartbeat or changed input file.
        if self.startup_stamp is not None:
            if file_stamp(self.sources) == self.startup_stamp and self.body.current() is None:
                return self.cached
            self.startup_stamp = None
        if not self.report.is_file():
            return json.loads(self.seed.read_bytes()) if self.seed.is_file() else None
        state = read_report(self.report.read_text(encoding="cp1252"))
        if state["drawn"]:
            trip = read_trip(self.trip)
            if trip is not None:
                state["weapon_hand"] = trip[1]
        if state["face_tag"]:
            state["face_values"] = list(read_face(self.face.read_bytes(), state["face_tag"]))
        return state


def run(config, build, watch):
    wardrobe = None
    previous = stamp = last_error = None
    next_check = 0
    watched = [config]
    while True:
        try:
            if time.monotonic() >= next_check:
                next_check = time.monotonic() + 10
                if stamp != file_stamp(watched):
                    cfg = json.loads(config.read_text(encoding="utf-8-sig"))
                    child.cache_clear()
                    GameFiles.loose.cache_clear()
                    game = GameFiles(cfg["data"], cfg.get("profile"), cfg.get("plugins"))
                    items = catalog(game, build)
                    replacement = Wardrobe(game, items)
                    if wardrobe:
                        wardrobe.mesh.cache_clear()
                    wardrobe = replacement
                    report = Path(cfg.get("report", game.data.parent / "WebcamWalkAppearance.tsv"))
                    appearances = AppearanceFeed(report, build/SAVE_SEED, BodyStatus(config))
                    watched = [config] + [game.loose(name) for name in game.plugins]
                    if game.profile:
                        watched.extend(game.profile / name for name in ("modlist.txt", "plugins.txt", "loadorder.txt", "archives.txt", "Fallout.ini", "FalloutCustom.ini"))
                    stamp = file_stamp(watched)
                    previous = None
                    print("Avatar catalog:", dict(Counter(v["type"] for v in items.values())), flush=True)
            if wardrobe is None:
                if not watch: raise ValueError("No usable game profile")
                time.sleep(.5)
                continue
            state = appearances.current()
            if state is not None and state!=previous:
                outfit=wardrobe.assemble(state)
                if not outfit["parts"]: raise ValueError("No usable avatar geometry")
                atomic_json(build/"outfit.json",outfit)
                atomic_json(build/SAVE_SEED,state)
                print("Avatar equipped:",", ".join(outfit["equipped"]) or "base body",
                      " | unavailable:",outfit["unavailable"],flush=True)
                previous=state
        except (OSError,ValueError) as e:
            if not watch: raise
            if str(e)!=last_error: print("Avatar gear:",e,flush=True)
            last_error=str(e)
        if not watch: break
        time.sleep(.5)


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--config",type=Path,default=BUILD/"game.json")
    parser.add_argument("--build",type=Path,default=BUILD)
    parser.add_argument("--watch",action="store_true")
    args=parser.parse_args()
    run(args.config,args.build,args.watch)
