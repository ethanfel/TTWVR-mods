# TTWVR Advanced Sorting

Filter and sort the **Items** list in WristBoy and PauseBoy.

Install the [Advanced Sorting ZIP](https://github.com/ethanfel/TTWVR-mods/releases/download/v1.1.9-r1/TTWVR-Advanced-Sorting-1.1.9-r1.zip) as its own mod in MO2 and enable it. Requires Tale of Two Realities VR 1.1.8 or 1.1.9, xNVSE and JIP LN NVSE. You can install it on its own or alongside Advanced Holsters.

| Screen | Show a group | Change the order |
| --- | --- | --- |
| WristBoy | Hold either grip and use the previous-tab control. | Hold either grip and use the next-tab control. |
| PauseBoy | Click **Show** in Aid or Misc. | Click **Order** in any Items tab. |

**Aid** has Medicine, Chems, Food & drink, and Other. **Misc** has Cases & hulls, Crafting components, and Other. The mod reads ammo and recipe records from your load order. A case used in a recipe appears under Cases & hulls. Choose **All** to see the whole tab.

**Order** cycles through Name, Heaviest item, Heaviest stack, and Recently acquired. Weight uses the item's base weight. Recently acquired moves a stack up when you get more of it. Older items start in alphabetical order. Pickup history follows your save. ShowOff NVSE 1.60+ provides individual acquisition events. Without it, the addon tracks net increases between inventory samples.

The two menus share your preferences in `NVSE/Plugins/TTWVRAdvancedSorting.ini`. Build the standalone ZIP with `make sorting-package`.
