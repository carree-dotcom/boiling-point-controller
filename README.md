# Boiling Point: Road to Hell, Xbox controller mod

A proxy `DINPUT.dll`. The game loads it instead of the Windows one; it passes
everything through and adds the controller. No game file is changed.

![Controller layout](docs/controller-layout.png)

## AI use

This mod was made with AI. Claude (Anthropic) wrote the code, tests, texts and layout image, and analysed the game's
program files to find out where to hook in. A person decided what to build and tried it in the game. No experienced
programmer has reviewed the code. It runs inside the game process, so look at the source if you want to be sure, and
back up your saves.

## Install / uninstall

Copy `build\DINPUT.dll` and `build\controller.ini` to the folder with `Xenus.exe`:
`...\Boiling Point Road to Hell\gamedata\BoilingPoint`

To uninstall, delete `DINPUT.dll`, `controller.ini` and `controller.log` there.

### As ASI plugins

Use this if you already have an ASI loader, for example for another mod. There are two plugins, and each works without
the other:

| Plugin | Does | Settings |
| --- | --- | --- |
| `controller.asi` | the controller | `controller.ini` |
| `hudscale.asi` | larger HUD and texts, see "HUD size" | `hudscale.ini` |

1. Put the Win32 version of [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases) next to
   `Xenus.exe`, named `dinput.dll` or `winmm.dll`. The game does not load the name `dinput8.dll`.
2. Delete this mod's own `DINPUT.dll` first if you have it. To Windows that is the same name as `dinput.dll`.
3. Put the plugins you want and their `.ini` files in the folder `plugins`. The logs are written there too.

`HudScale` in `controller.ini` only works for `DINPUT.dll`, which still does both. If both versions are installed, the
plugin does nothing and its log says so. Tried in the game with Ultimate ASI Loader 10.1.5 and
the Unofficial Patch, for a short time and in a 1280x720 window. Not tried together with Radio Mod.

Turn Steam Input off for this game (Steam > game Properties > Controller >
Disable Steam Input). A Steam layout that also sends keys causes double input.

## Settings

Edit `controller.ini` in the game folder. Changes apply while the game runs.
The buttons send keys, so if you rebind keys in the game, change them here too.

If a button does something outside the game, another program has claimed its key as a global shortcut. For example,
SoundSwitch can use F7, which is quick save. Change the shortcut in that program.

Steam's default screenshot key is F12, and so is the game's key for taking everything (hold Y). To avoid a screenshot
every time, change it in Steam > Settings > In Game.

## Modes

The mod follows what the game is doing and switches by itself:

| Mode | Active when | Difference |
| --- | --- | --- |
| On foot | normal play | the `[Buttons]` layout |
| Vehicle | the player's input goes to a car, tank, boat, helicopter or plane | RT forward, LT backward, RB fire, LB right mouse button, A start engine / up, B stop engine / down, X jump key, L3 reload, stick only steers |
| Menu | the engine has switched game input off (menu, inventory) | left stick / D-pad move the cursor, A left click, B Esc, X right click (quest log: delete), LB / RB scroll |
| Map | the map screen is open | right stick moves the map (`MapSpeed`), left stick or D-pad moves the cursor, other buttons as in menus. With the mouse the map still scrolls at the edge |
| Conversation | the answers are on screen, or somebody speaks and you cannot walk away | left stick / D-pad choose an answer, A confirms it or skips the speech, B leaves if the game allows it. The highlighted answer shows the button instead of F1, F2 |

In a car the game steers with the mouse. The mod keeps the right stick away from that: in the 3rd person camera it looks
around, and the view turns back to straight ahead a second after you let go (`CarLookSpeed`, `CarLookReturn`). In 1st person it
does nothing, because the game has no car interior to look at; LB looks backwards there. A real mouse still steers. Boats, tanks and aircraft use the mouse to aim or fly, so the right stick still does that there. Code: `src/carlook.c`.

In a popup with a check mark and a cross (trading, containers, upgrading, "how many"), tapping A accepts and B declines,
wherever the cursor is. Holding A still drags and X still moves things, so you can add more before you accept. With the
cursor on the popup itself, a tab or a scroll bar, A stays a normal click. In "how many", D-pad left / right
changes the amount by 1 and down / up by 10; hold it to repeat. `PopupButtons=0` switches this off. Code: `src/popup.c`.

In the quest log (Back), X deletes the chosen quest, as the Delete key does. The game moves it to the deleted quests; choose it
there and press X again to bring it back. The main story cannot be deleted. Change the button under `[QuestLog]` in
`controller.ini`; any menu button can get another key there. Code: `src/questlog.c`.

`MenuCursor=0` and `VehicleTriggers=0` in `controller.ini` switch these off.
`controller.log` records every mode change, useful if a screen is not recognised.

## Saving without a keyboard

The game only saves in a place that has a name, and a name takes a keyboard. When you click an empty place on the
load / save screen with the controller, the mod types a name for you: SAVE 4 to SAVE 16, after the place. Then choose Save.
The game adds the date and time itself. With a keyboard you can still change the name. The first three places belong to
quick save. `SaveName=0` switches this off. Code: `src/savename.c`.

## Aiming

In the game the right mouse button is a switch: one press starts aiming, the next one ends it, and letting go does
nothing. With `HoldToAim=1` you aim as long as you hold LT (on foot, the button set to `MOUSE2`). The game also ends aiming
by itself when you turn the view fast or walk. Neither does that while LT is held. Aiming while walking makes the game a
bit easier; with `AimWhileWalking=0` walking ends it again, and aiming returns when you stand still with LT held.
`HoldToAim=0` brings back the switch. If Magnify is on another
key in the game, LT is a plain right mouse button. A real mouse works as before. Code: `src/aim.c`.

## Holding buttons

| Setting in `controller.ini` | What it does |
| --- | --- |
| `[Hold]` | On foot, holding a button for `HoldTime` does something else. Default: hold LB chooses from the quick select bar, hold RB from the actions in the bottom right corner (see below), hold X puts the weapon away, hold B goes prone, hold Y takes everything or opens a car's trunk (see below). The normal action then comes when you let go. |
| `[BackLayer]` | Hold Back and press another button: phone (A), binoculars (B), ammo type (X), notepad (Y), cameras (LB, RB, R3), hero parameters, mini map, sleep, time (D-pad up, down, left, right). A tap on Back still opens the objectives. `BackLayer=0` switches it off. |

`WEAPONBAR` (hold LB) shows the game's quick select bar for as long as you hold it. Move with the right stick or D-pad
left / right, let go to take what is highlighted. Empty slots are skipped, the last one puts the weapon away, and letting
go without moving changes nothing. Pressing D-pad left / right right after LB opens the bar without waiting. The mod
presses the number key of the slot, so an item such as a medkit is used at once, as with the keyboard.
A tap on LB is still the previous weapon; LB and RB step through the same slots, and the bar shows up for two seconds
when that changes the weapon. Code: `src/weapons.c`.

`ACTIONS` (hold RB) chooses from the list in the bottom right corner. The game puts everything there that you can do with
what is in front of you: get into a vehicle, open its trunk, refuel or repair it, take one item or all items from a
container or body, and fraud and graft with someone who does not trust you. While you hold RB the chosen entry has green
text and the others are darker. Move with the right stick or D-pad left / right, let go to do it. **Letting go without
moving does the first entry.** B closes it without doing anything. If the chosen entry disappears before you let go,
nothing happens. A tap on RB is still the next weapon, and without a list RB is a normal button. The mod presses the
function key (F1 to F12) of the entry. With `ButtonPrompts=1` the list shows "Hold RB" once instead of F1, F2 and so on;
the keys themselves still work. Code: `src/actions.c`.

`TAKEALL` (hold Y) is a shortcut that works while the game shows the contents of a container or body in the bottom right corner. It
presses F12, the game's own key for taking everything. Without that list Y is a normal button, also when you hold it,
which the game needs for placing TNT. The mod reads from `game.dll` whether the list is there.

At a vehicle the same corner shows a menu. Tap Y is the first entry (get in), hold Y the second (F2, the trunk). If you
carry something that adds more entries, `VEHICLE3` and `VEHICLE4` (hold D-pad up, hold D-pad down) choose them.

`CROUCH` and `PRONE` are made by the mod. The game's crouch key only works while it is held, so the mod uses
the game's prone and upright keys instead, which go one step down or up (standing, crouched, prone). It reads
the current stance from the player that the game simulates (`sv_ent` in `vital.dll`), so it also follows the keyboard and
loaded saves. The drawn player (`cl_ent`) never gets the stance. If the stance cannot be read, the mod counts its own
presses, and the log says so.

## How it works

| Input | Route |
| --- | --- |
| Right stick, triggers, bumpers | added to the DirectInput mouse state |
| Left stick | virtual joystick, read by the engine's own unused joystick code |
| Other buttons | key presses (SendInput), only while the game has focus |

The engine does not scale joystick input by frame time, so the DLL compensates;
otherwise walking speed would depend on frame rate.

## Build and test

`.\build.ps1` builds the DLL and, in `build\plugins`, the ASI plugins. It needs w64devkit (x86) in `tools\w64devkit`.

`.\build.ps1 -Test` also builds `build\test\harness.exe`, which runs the game's
own `vital.dll` with a simulated controller. Copy `vital.dll`, its DLL and `.dlv`
dependencies and `GAME.INI` to `build\test` first, then run
`build\test\harness.exe <full path of build\test>` and leave mouse and keyboard alone.

## HUD size

The game draws its HUD in fixed pixels, so at 2560x1440 the texts are tiny on a TV. `HudScale` in
`controller.ini` (`hudscale.ini` for the plugin) enlarges the HUD, help windows and texts: 1 = off, 2 suits 1440p, 1.5 suits 1080p. It starts at 1 in `controller.ini` and at 1.5 in `hudscale.ini`.
The 3D world keeps its full resolution. Restart the game after changing it.

Tried in the game at 2560x1440 with scale 2: menus, help windows, conversations, inventory, map and driving. A weapon
with a scope and other scales or resolutions were not tried. The scale is limited so that the game always sees at least 800x600. Images get softer, because
the originals are small. The log says whether it is active; on a version of the game that the mod does not
recognise, the HUD stays as it was. Code: `src/hud.c`, test: `build\test\hud.exe <folder with the game's exe and DLLs>`.

## Button names in texts

With `ButtonPrompts=1` the mod adds the controller button wherever the game shows a key name: the controls
screen and the help popups ("Space or A"). It redirects `kmGetHardkeyName` in `vital.dll` in memory. Help texts
use the vehicle buttons for vehicles (`tutorialShow` in `game.dll` is redirected too, to know which vehicle a text is about); the controls screen always shows the buttons on foot. LS = left stick.

The controls screen of `Xenus.exe` can hang while shrinking a long key name to its column. `FixTextFit` patches
that loop in memory. If the code is not recognised, names on that screen stay unchanged. `test\fit.c` reproduces
the hang with the real code (needs a copy of `Xenus.exe` in the test folder).

## License

[MIT](LICENSE), for the mod's own code and files, including the earlier versions in this repo. *Boiling Point: Road to
Hell* and its files belong to their owners and are not part of this repo. This is an unofficial fan mod.
