"""Maintain the standalone downloads linked from the add-on guides."""
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

TAG = "current"
VERSION = re.compile(r"-v?\d+\.\d+\.\d+(?:-r\d+)?(?=-Ready-to-Play\.zip$|\.zip$)")
PACKAGES = {
    "TTWVR-Advanced-Holsters.zip", "TTWVR-Advanced-Sorting.zip", "TTWVR-Alcohol.zip",
    "TTWVRBearTraps.zip", "TTWVRClutterAudio.zip", "TTWVR-Field-Lights.zip",
    "TTWVR-Field-Lights-Interiors.zip", "TTWVR-Field-Weapons.zip", "TTWVR-Field-Weapons-Classic.zip",
    "TTWVR-Night-Vision-Gesture.zip", "TTWVR-OBS-Control.zip", "TTWVR-Physical-Canteen.zip",
    "TTWVR-Physical-Lockpicking-Grab-Doors.zip", "TTWVR-Physical-Lockpicking-Ready-to-Play.zip", "TTWVR-Physical-Walking.zip",
    "TTWVR-Readable-Books-Kit.zip", "TTWVR-Holster-Editor.zip", "TTWVR-Holster-Editor.html",
    "TTWVR-RT-Spotlight-Probe.zip", "TTWVR-Personal-VR-Defaults.zip", "TTWVR-RT-Lighting-Intensity.zip",
}


def newest_packages(releases):
    result = {}
    published = (r for r in releases if not r["draft"] and r["tag_name"] != TAG)
    for release in sorted(published, key=lambda r: (r["published_at"], r["id"]), reverse=True):
        for asset in release["assets"]:
            name = VERSION.sub("", asset["name"])
            if name not in PACKAGES or name in result or asset["state"] != "uploaded":
                continue
            if release["prerelease"] and name != "TTWVR-RT-Spotlight-Probe.zip":
                continue
            result[name] = (release["tag_name"], asset)
    return result


def gh(*args):
    return subprocess.check_output(["gh", *args], text=True)


def api(endpoint, *args):
    return json.loads(gh("api", endpoint, *args))


def sync_package(repo, release_id, name, tag, source):
    endpoint = f"repos/{repo}/releases"
    digest = source["digest"]
    if not digest or not re.fullmatch("sha256:[0-9a-f]{64}", digest):
        raise ValueError(f"Missing SHA-256 for {tag}/{source['name']}")
    assets = {a["name"]: a for a in api(f"{endpoint}/{release_id}/assets?per_page=100")}
    old = assets.get(name)
    pending_name = f"pending-{digest[7:]}-{name}"
    backup_name = f"previous-{name}"
    backup = assets.get(backup_name)

    def rename(asset, new_name):
        return api(f"{endpoint}/assets/{asset['id']}", "-X", "PATCH", "-f", f"name={new_name}")

    def remove(asset):
        gh("api", f"{endpoint}/assets/{asset['id']}", "-X", "DELETE")

    if backup and not old:
        old = rename(backup, name)
        backup = None
    if backup:
        remove(backup)
    if old and old["digest"] == digest:
        return

    pending = assets.get(pending_name)
    if pending and (pending["state"] != "uploaded" or pending["digest"] != digest):
        remove(pending)
        pending = None
    if not pending:
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / pending_name
            gh("release", "download", tag, "--repo", repo, "--pattern", source["name"], "--output", str(path))
            with path.open("rb") as stream:
                actual = hashlib.file_digest(stream, "sha256").hexdigest()
            if digest != "sha256:" + actual:
                raise ValueError(f"Checksum mismatch for {tag}/{source['name']}")
            gh("release", "upload", TAG, "--repo", repo, str(path))
        pending = next(a for a in api(f"{endpoint}/{release_id}/assets?per_page=100") if a["name"] == pending_name)
    if pending["digest"] != digest or pending["state"] != "uploaded":
        raise ValueError(f"GitHub could not verify {pending_name}")

    if old:
        rename(old, backup_name)
    try:
        rename(pending, name)
    except subprocess.CalledProcessError:
        if old:
            rename(old, name)
        raise
    if old:
        remove(old)
    print(f"{name} -> {tag}/{source['name']}", flush=True)


def main():
    repo = os.environ["GITHUB_REPOSITORY"]
    pages = api(f"repos/{repo}/releases?per_page=100", "--paginate", "--slurp")
    releases = [r for page in pages for r in page]
    current = next(r for r in releases if r["tag_name"] == TAG)
    for name, (tag, source) in newest_packages(releases).items():
        sync_package(repo, current["id"], name, tag, source)


if __name__ == "__main__":
    main()
