# Game-patch maintenance

Sovereign Fix reads a few things from the game through POEFixer. Nothing in it is an address or an offset, so it depends only on these staying the same.

| Item | Used for | If it changes |
|---|---|---|
| Inventory name `PassiveJewels1` | Finding the socketed jewels and their on-screen rectangles | "No Pale Sovereign's Demand found" |
| Item path containing `JewelDiamond`, and a mod whose stat key contains `conquerors_demand` (or the English name) | Recognising the jewel | "No Pale Sovereign's Demand found" |
| Right-click takes a socketed jewel out, left-click with a jewel on the cursor puts it in | The fix itself | "Clicking the socket did not take the jewel out", nothing changed |
| Stats `is_tracking_*_mod_affinity` (keys 29314-29332 in the build of 2026-12-18) | First check of whether the affinities work, until the plugin has learned the stats from a re-socket | The plugin re-sockets in every area (harmless) and learns the new keys |
| `CurrentWeaponIndex` 1 = weapon set II | Skipping the fix when weapon set II already works | The fix runs in every area (harmless) |

If GGG fixes the bug, turn off **Fix automatically** or disable the plugin.
