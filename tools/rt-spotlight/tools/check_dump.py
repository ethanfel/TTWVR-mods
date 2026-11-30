"""Check whether the two fixture nodes made it into TTWVR's submitted lamp list."""
import argparse
import math
from pathlib import Path
import sys

POINT = "FLControlPoint"
SPOT = "FLExplicitSpot"


def analyze(lines):
    fixtures = {}
    submitted = set()
    for line in lines:
        row = line.rstrip("\r\n").split("\t")
        if row[0] == "P" and len(row) >= 10 and row[4] in (POINT, SPOT):
            fixtures.setdefault(row[2], {})[row[4]] = row
        elif row[0] == "L" and len(row) >= 9:
            submitted.add(row[8].upper())

    valid = 0
    missing = 0
    for ref, pair in fixtures.items():
        if POINT not in pair or SPOT not in pair:
            continue
        point, spot = pair[POINT], pair[SPOT]
        if "NiPointLight" not in point[3] or "NiSpotLight" not in spot[3]:
            continue
        try:
            values = [float(node[i]) for node in (point, spot) for i in (7, 8)]
        except ValueError:
            values = []
        if not values or any(not math.isfinite(v) or v <= 0 for v in values):
            print(f"{ref}  Inconclusive. Check both lights' radius and brightness.")
            continue
        if point[1].upper() not in submitted:
            print(f"{ref}  Inconclusive. The point-light control did not reach RT.")
            continue
        valid += 1
        has_spot = spot[1].upper() in submitted
        missing += int(not has_spot)
        print(f"{ref}  Point submitted. Spotlight {'submitted' if has_spot else 'missing'}.")
    if not valid:
        print("No complete fixture with a submitted point-light control.", file=sys.stderr)
        return 2
    if missing:
        return 1
    print("Check the red cone and its shadows in both eyes.")
    return 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("dump", type=Path)
    args = parser.parse_args()
    with args.dump.open(encoding="utf-8-sig", errors="replace") as file:
        sys.exit(analyze(file))
