# Pale Sovereign Fix

A POEFixer plugin that works around a Path of Exile 2 bug with the unique jewel Pale Sovereign's Demand.

After every area change (maps, hideout, towns), the jewel's affinities stop applying to weapon set II. Weapon set I keeps them. Taking the jewel out of its passive tree socket and putting it back restores them until the next area change. This plugin does that for you right after each map loads.

> **Disclaimer.** This plugin is provided for testing the POEFixer framework only. It is a plugin for POEFixer and is meant to run only under it. It is not part of the framework itself. It sends mouse and keyboard input to the game. Using it with your own game account is entirely at your own risk. It is provided "as is", without warranty of any kind, and the author accepts no responsibility for any consequence of its use, including action taken against your account.

## Install

Download `PaleSovereignFix.zip` from the Releases page and extract it into the POEFixer folder. It creates `Plugins\PaleSovereignFix\`. Then enable the plugin in the Plugins tab.
Up to version 1.1.0 the plugin was called SovereignFix and lived in `Plugins\SovereignFix\`. If you have that folder, delete it after installing so the plugin doesn't run twice. To keep your settings, first copy `Plugins\SovereignFix\config\` to `Plugins\PaleSovereignFix\config\`.

## Use

1. Open the plugin's settings. If the passive tree doesn't open with P in your game, set the **Passive tree key**. It can include Ctrl, Shift or Alt, for example Ctrl+U.
2. Play as usual. About 1 second after a new area loads, the plugin opens the passive tree, right-clicks the jewel out of its socket, puts it back and closes the tree. The game is paused while the tree is open.

On weapon set II the plugin first checks whether the affinities already work, and does nothing if they do. On weapon set I it can't see the state of weapon set II, so it always re-sockets.

If the passive tree can't open when the map loads, for example on a battle preparation screen, the plugin waits. It tries again once the game's screen changes, which is when you land on the map. It makes at most 3 attempts per area.
Towns and hideouts are left alone unless **Also in town and hideout** is on. An optional **Fix key** re-sockets the jewel once whenever you press it in the game. It can also include Ctrl, Shift or Alt.

If the socket is outside the tree view, the plugin zooms the tree out and drags it until the socket is in view. Each drag starts on empty space, never on a passive, so no point can be allocated. If the tree was already open when the fix started, it stays open afterwards.

While a fix runs, your own mouse is blocked, so moving it can't throw the clicks or drags off. The block ends as soon as the jewel is back in its socket, when the fix stops for any reason, and after 4 seconds at the latest. The keyboard is never blocked.

After the tree closes, the plugin checks that the jewel is in its socket and not on your cursor. On weapon set II it also waits up to 0.8 seconds for the affinities to come back, and runs the fix once more with slower clicks if they don't.

Press Esc to stop a running fix. If the plugin is stopped while the jewel is on your cursor, it tells you so, and you put the jewel back by hand.

## How it works

- The jewel's socket position comes from the game's passive jewel inventory, which gives each socketed jewel's rectangle on screen while the passive tree is open. Nothing has to be set up. While the plugin zooms and drags, it follows the socket's own tree element, which can be read every frame.
- The clicks follow each other without waiting. The game often takes the jewel out only after the first left-click, so the plugin closes the tree only after it has seen the jewel leave the socket and come back. It reads the socket and the game's cursor inventory for that, and left-clicks again while the jewel is on the cursor.
- Whether the affinities work is read from the player's stats. The plugin remembers which stats appear after its first re-socket, so a patch that renumbers stats doesn't break it.
- The game's memory is only read, never written. Input is sent with the normal Windows input functions.

[MAINTENANCE.md](MAINTENANCE.md) lists what may need updating after a game patch.

## Build

The plugin compiles against the POEFixer plugin SDK, which is not included here.

1. Clone [POEFixer/ExamplePlugin](https://github.com/POEFixer/ExamplePlugin). It has the `POEFixer/` SDK folder, `tools/` and the `Directory.Build.*` files.
2. Copy `PaleSovereignFix.sln` and `Plugins/PaleSovereignFix/` from this repository into that clone.
3. Open `PaleSovereignFix.sln` and build **Release | x64**. The DLL is written to `x64\Release\Plugins\PaleSovereignFix\PaleSovereignFix.dll`.
4. Run `python make_zip.py <path of the clone>` to build `PaleSovereignFix.zip`.

After editing `lang/en.json`, run `python tools/plugin_i18n/gen.py Plugins/PaleSovereignFix`. To check every language, run `python tools/plugin_i18n/gen.py --gate --check Plugins/PaleSovereignFix`.
