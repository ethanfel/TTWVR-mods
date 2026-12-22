# Help and removal

| What you see | What to check |
| --- | --- |
| The game starts with ordinary lockpicking | Confirm the mod and `TTWVRLockKit.esp` are enabled and that TTWVR is 1.3.4, 1.2, 1.1.9, 1.1.8, 1.1.7 or 1.1.6. For a manual install, check that the ESP is directly in `Data`. |
| I can’t assign the pin | Carry at least one bobby pin and highlight it under **Items → Misc**. In **WristBoy**, keep the other hand near the wrist screen, click the right stick, tilt it toward a slot, then center it to confirm. In **PauseBoy**, hold Hotkey, choose a direction, then release Hotkey. |
| A particular object has no usable world lock | Stow the tools and activate it for the close-up interaction. Live placement covers 101 model paths, including standard safes, ammo boxes, toolboxes and many doors. Replacement meshes can move the latch. |

On supported doors and containers, the physical lock stays visible even when your Lockpick skill is too low. It disappears when the object is unlocked, including when the other side of a door is unlocked.

## Check the log

Look for `TTWVRPhysicalLockpicking.log` under `NVSE/Plugins` in the installed addon or your manager's **Overwrite** folder. Check the entries from your latest launch.

- `plugin_loaded` with `release="1.3.4-r1"` identifies the running addon.
- On 1.3.4 and 1.2, `motion_shaders source=game host=1.3.4` (or `host=1.2`) confirms that the addon left the world shaders to the game. Restart Fallout after an update so it loads those shaders. If you previously used the asset preparation tool and your lockpicking mod still contains its own `Shaders/shaderpackage*.sdp` files, replace that mod directory with the ready-to-play ZIP.
- On TTWVR 1.3.4, `host_layout version=1.3.4 anchor_stride=32` confirms the addon recognized the installed host.
- `host_input_active backend=OpenVR` or `host_input_active backend=OpenXR` identifies the backend selected by TTWVR. The addon uses the same one.
- If a world lock appears but activation opens the flat minigame, check for `host_input_active` and `native_scene_frame ... applied=1` after activating it. If either is missing, share the addon log and `TTWVR.log` from that launch. In a Virtual Desktop setup, the `runtime` line in `TTWVR.log` identifies which OpenXR runtime handled the session.
- In the latest `lock_placement` line, `driver=axial-twist` identifies wrist twisting. `direction=clockwise` or `direction=counterclockwise` gives the turn for that door face. An older INI with `ScrewdriverMode=0` selects the sideways push.
- For a slowdown when using a key, share the addon log after leaving the close-up. `physical_key_closeup` records opening time. `physical_key_perf` records game-update intervals and key processing time while the key is waiting, held or seated.
- `live_mount_surfaces loaded=1 kinds=101` confirms the live lock placements loaded.
- `plugin_bypass disabled=1` means an environment override disabled the addon. Clear `DISABLE_TTWVR_PHYSICAL_LOCKPICKING` and any `TTWVR_PHYSICAL_LOCKPICKING=0` setting.

If the addon INI is missing, 1.3.4-r1 recreates it at the next launch. Look for `settings_created` in the addon log. A mod manager may put the new file in Overwrite. If the folder is read-only, the addon uses the packaged defaults in memory.

## Manual install and updates

**Manual install.** Back up matching files in `Fallout New Vegas/Data`, then extract the player ZIP directly into that folder. Enable `TTWVRLockKit.esp` in your VR profile. It belongs alongside `FalloutNV.esm`.

**Updating.** Back up your customized `NVSE/Plugins/TTWVRPhysicalLockpicking.ini`, replace the previous addon in the same profile, then restore your INI. Restart Fallout so it reloads the addon and shaders.

**Compatibility.** The player ZIP works on Windows and Linux with stock textures or packs such as NMC. Controller input and haptics use TTWVR’s selected backend, including OpenVR and OpenXR. The ZIP is ready to use with your existing launcher.

## Remove the addon

Close Fallout and disable the mod and `TTWVRLockKit.esp` in the profile. For a manual install, remove the files listed in the ZIP and restore any files backed up before installation. Its optional shader cache in `Data/LPVR` (or your manager’s Overwrite folder) can also be removed.

[Windows install](install-windows.md) · [Linux install](install-linux.md)
