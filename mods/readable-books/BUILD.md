# Building the kit

On Linux, use Python 3.12 with Pillow 11, NumPy and PyFFI 2.2.3; the DejaVu fonts; 7-Zip and unrar; i686-w64-mingw32-g++; and Go. The stock game meshes are read from Fallout - Meshes.bsa beside the supplied FalloutNV.esm. Provide the same TTW/YUP overrides as your target game.

```sh
python bake.py "$SKILL_ARCHIVE" "$LIBRARY_ARCHIVE"
python build.py "$FALLOUT_MASTER" "$LIBRARY_ARCHIVE" "$TTW_MASTER" "$YUP_MASTER"
python kit.py "$SKILL_ARCHIVE" "$LIBRARY_ARCHIVE"
```

The first command reads the original plugin records and bakes the DDS spreads. The second builds the game files and independent packs. The third produces both activators, their source and the distributable kit. Source hashes must match the downloads used for the bake. Players only use the activator.

After activating both collections, run `python tests/verify_print.py build/r7-bake <activated.zip>` to compare every packed mip to its original print. For an isolated timing run, build the probe with `python tests/timed_reader.py build/timing` and run `RBR_LAB_TIMING_OVERLAY=build/timing RBR_TEST_ZIP=<activated.zip> python tests/lab.py` on the lab host. Timing entries in `TTWVRReadableBooks.log` measure the reader's time on the game thread.

The lab defaults to TTWVR 1.1.9 with the book held in the left hand. Set `RBR_LAB_TTWVR=1.1.8` to test the older host or `RBR_LAB_HAND=right` to hold the book in the right hand and turn pages with the left.
