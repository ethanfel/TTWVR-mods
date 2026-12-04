# Graphics patches

These optional patches work with **TTWVR 1.2 and 1.1.9** and require **JIP LN NVSE**. The steps below use Mod Organizer 2 on Windows. You can use either patch or both.

## Virtual Desktop resolution flicker

If Virtual Desktop’s resolution percentage jumps between two values with **Frame Gen** on, `fillhalf 0` makes generated frames use the same output size as regular frames at your chosen resolution. [Download the VD frame size patch (ZIP)](../../assets/graphics-patches/TTWVR-VD-Frame-Size.zip?raw=1)

- **Edit** `FullSizeGeneratedFrames.txt` in `NVSE/user_defined_functions/TTWVRLocal`
- **Log message** `generated pictures drawn at the full size`

## Ray-traced light trails

If bright edges leave a trail when you move with **Ray Tracing** on, `rt alt 0` updates lighting for both eyes every frame. This can reduce the trail and may lower FPS. [Download the RT light trails patch (ZIP)](../../assets/graphics-patches/TTWVR-RT-Light-Trails.zip?raw=1)

- **Edit** `gr_TTWVR_RT_Every_Frame.txt` in `NVSE/Plugins/scripts`
- **Log message** `[rt] each eye lit every other frame: off - every frame`

## Install in Mod Organizer 2

1. Choose **Install a new mod from an archive**, select the ZIP, and tick the patch in MO2’s left pane.
2. In File Explorer, open **Documents → My Games → FalloutNV**. Confirm it contains `TTWVR.log`, then copy the folder path from the address bar. This also works if your Documents folder is in OneDrive.
3. In MO2, right-click the patch and choose **Open in Explorer**. Open the file listed for that patch above. Replace every `YOUR-FALLOUTNV-FOLDER` with the copied path, using forward slashes, and save. For example, `D:/OneDrive/Documents/My Games/FalloutNV`.
4. Launch TTWVR through MO2 with the relevant feature enabled. Open `TTWVR.log` and check for the message listed above.

The patch runs on each launch. To undo it, untick it in MO2 and restart the game.
