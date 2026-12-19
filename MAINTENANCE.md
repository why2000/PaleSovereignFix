# Game-patch maintenance

Pale Sovereign Fix reads a few things from the game through POEFixer. Nothing in it is an address or an offset, so it depends only on these staying the same.

| Item | Used for | If it changes |
|---|---|---|
| Inventory name `PassiveJewels1` | Finding the socketed jewels and their on-screen rectangles | "No Pale Sovereign's Demand found" |
| Inventory name `Cursor1` | Seeing the jewel on the cursor between the clicks and after the tree closes | The plugin relies on the socket alone, and waits 0.45 s after the right-click before trusting a socketed jewel |
| Item path containing `JewelDiamond`, and a mod whose stat key contains `conquerors_demand` (or the English name) | Recognising the jewel | "No Pale Sovereign's Demand found" |
| Right-click takes a socketed jewel out, left-click with a jewel on the cursor puts it in | The fix itself | "Clicking the socket did not take the jewel out", nothing changed |
| Stats `is_tracking_*_mod_affinity` (keys 29314-29332 in the build of 2026-12-18) | First check of whether the affinities work, until the plugin has learned the stats from a re-socket | The plugin re-sockets in every area (harmless) and learns the new keys |
| Left-drag on empty tree space moves the view, the mouse wheel zooms it | Bringing an off-screen socket into view | "could not be moved to the jewel's socket", nothing clicked |
| The set of visible top-level UI panels changes when a screen such as the battle preparation gives way to the game | Retrying the automatic fix after the tree could not open | The fix waits after its first attempt; the Fix key still works |
| `CurrentWeaponIndex` 1 = weapon set II | Skipping the fix when weapon set II already works | The fix runs in every area (harmless) |

If GGG fixes the bug, turn off **Fix automatically** or disable the plugin.
