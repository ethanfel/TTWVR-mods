# TTWVR Advanced Sorting

Filter and sort your Pip-Boy, vendor and container inventories. Craft at home using components from nearby storage.

Install the [Advanced Sorting ZIP](https://github.com/ethanfel/TTWVR-mods/releases/download/current/TTWVR-Advanced-Sorting.zip) as its own mod in MO2 and enable it. Requires Tale of Two Realities VR 1.3.4, 1.2, 1.1.9 or 1.1.8, xNVSE and JIP LN NVSE. You can install it on its own or alongside Advanced Holsters.

| Screen | Show a group | Change the order |
| --- | --- | --- |
| WristBoy | Hold either grip and use the previous-tab control. | Hold either grip and use the next-tab control. |
| PauseBoy | Click **Show** in Aid or Misc. | Click **Order** in any Items tab. |
| Vendor or chest (full trade screen) | In Aid or Misc, point at **Show** below the list and click. | Point at **Order** at the bottom center and click to sort both lists. Recently acquired applies to your side. |

**Aid** has Medicine, Chems, Food & drink, and Other. **Misc** has Cases & hulls, Crafting components, and Other. The mod reads ammo and recipe records from your load order. A case used in a recipe appears under Cases & hulls. Choose **All** to see the whole tab. Both trade panes share the group choice when they show the same category.

**Order** cycles through Name, Heaviest item, Heaviest stack, and Recently acquired. Weight uses the item's base weight. Recently acquired moves a stack up when you get more of it. Older items start in alphabetical order. Pickup history follows your save. ShowOff NVSE 1.60+ provides individual acquisition events. Without it, the addon tracks net increases between inventory samples.

### Crafting at home

Use a workbench or reloading bench as usual. The ingredient list includes eligible supplies in nearby unlocked containers. Confirming a batch uses what you carry first, then takes the shortfall from the nearest chest. You can browse recipes or cancel without spending anything.

This works in the Megaton house, Tenpenny suite and Novac room once you have the key, in the Lucky 38 suite and the Sink, and in interiors explicitly owned by the player. Storage must be in the same room cell. Private, scripted and locked containers are skipped. The bench can use ordinary Misc components, ammo, ingredients and Aid used in a recipe.

`StorageRadius` under `[Crafting]` in `NVSE/Plugins/TTWVRAdvancedSorting.ini` defaults to `384` game units from where you stand at the bench. Set it to `0` to disable home storage. The same INI saves your sorting preferences.
