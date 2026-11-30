# TTWVR RT Spotlight

Developer test for native `NiSpotLight` support in Tale of Two Realities. In TTWVR 1.1.8, Fallout loads a green point light and a red spotlight from the same model. Only the green light reaches the ray tracer. Field Lights needs the red cone to follow a handheld torch across doors, walls and floors.

**[Download the MO2 test mod](https://github.com/ethanfel/TTWVR-RT-Spotlight/releases/download/probe-v1/TTWVR-RT-Spotlight-Probe.zip)** · [Renderer change and acceptance checks](RENDERER.md)

## Reproduce

1. Install and enable the ZIP in an MO2 test profile. Tick `RTSpotProbe.esp` in Plugins and turn on TTWVR ray tracing. The fixture contains one ESP and one original NIF and runs independently of Field Lights. Its only ESP master is `FalloutNV.esm`.
2. Load a test save near a dark wall. In the game console, enter `player.PlaceAtMe XX000800 1`. Replace `XX` with the two-digit hexadecimal load index of `RTSpotProbe.esp` from MO2’s right-hand Plugins tab. Close the console and let the scene render.
3. In your Windows **Documents → My Games → FalloutNV** folder, write the line `rt lampdump spotlight` to `NVVR-cmd.txt` while the game is running. TTWVR writes `NVVR-rtlamps-spotlight.txt` in the same folder. Look for `FLControlPoint` and `FLExplicitSpot`, or run the checker below.
4. Reload the test save to remove the spawned light pair.

```sh
python tools/check_dump.py "path/to/NVVR-rtlamps-spotlight.txt"
```

On 1.1.8 the expected result is **Point submitted. Spotlight missing.** A future renderer should submit both and show a red cone that turns with the fixture. To rotate it, use `prid <reference>` with the reference printed by the checker, read `GetAngle Z`, then use `SetAngle Z <new angle>`. Turn it 180° and back.

## Evidence

I tested the downloadable ZIP in Megaton under Proton with a simulated Monado headset and the TTWVR 1.1.8 RT helper. The game-side host used a Proton compatibility build with a longer helper startup timeout. Both lights reported a radius of 700 and brightness of 3.8. Only the point light had a matching submitted source pointer. The excerpt contains every submitted row matching either node. A native Windows headset run is still open. [Standalone probe dump](evidence/standalone-1.1.8.tsv)

An earlier Field Lights run recorded the same result. The last three images also show an attempt to shape a point light with an opaque sleeve. [Six Megaton captures](evidence/megaton.png) · [Field Lights dump](evidence/field-lights-1.1.8.tsv)

To rebuild the two-file probe, install the Python dependency from `requirements-build.txt` and run `python tools/build_probe.py`. The ZIP is written to `build/`. Source is licensed under GPL-3.0-only.
