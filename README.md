<h1 align="center"><img src="images/ReRun-Logo.svg" alt="ReRun" width="560"></h1>

ReRun plays **Cel Damage** on Linux, Steam Deck, Windows, Android and the Mac: alone, together on one screen, or online with up to 64 players.

[**Download**](https://github.com/FridiNaTor1/ReRun/releases/latest) · [Discord](https://discord.gg/yAqEFXQV2f) · [Report a problem](#when-something-goes-wrong)

The game is written anew in C++ after the original programs and draws with Vulkan. It is not an emulator. There are no files of the game
in here: **you need your own copy of Cel Damage**. The launcher reads it, checks every file and installs it.

## Which copy

| Version | What to choose in the launcher |
|---|---|
| PlayStation 3, Europe or USA (Cel Damage HD) | the file `CELDAMAGE.DPK`, or the folder that has it or its `USRDIR`. It has to be decrypted already: packages (`.pkg`) cannot be read |
| PlayStation 2, Europe (Cel Damage Overdrive) | the disc image (`.iso` or `.bin`), or a folder with all of its files |
| Xbox, USA or Europe | the disc image (`.iso`), or a folder with all of its files |
| GameCube, USA or Europe | the disc image (`.rvz`, `.iso`, `.gcm`, `.ciso` or `.gcz`), or a folder with all of its files |

**The PlayStation 2 version or a newer one is best.** The versions for Xbox and GameCube lack the arena Boss Bash and five weapons: Scimitar, Javelin, TNT Sheep,
Cloak and Lightning. If you have one of these two and a later one, install both: ReRun takes from the later one what the other lacks. The Xbox and GameCube versions are the same game.

The versions for PlayStation 4, PlayStation Vita and Switch cannot be installed.

A packed image (`.7z`, `.zip`, `.chd`, `.cso`) has to be unpacked first. Each version takes 350 to 600 MB. You need a graphics driver with Vulkan 1.1; if ReRun says that no graphics card offers it, install the newest driver of your graphics card.

## Getting it

Take the newest file from the [releases](https://github.com/FridiNaTor1/ReRun/releases):

| For | File |
|---|---|
| Linux, Steam Deck | `ReRun-Linux-x86_64.AppImage` |
| Windows 10 and 11 | `ReRun-Windows-x64-Portable.zip` |
| Android 9 or later | `ReRun-Android.apk` |
| Mac with Apple Silicon, macOS 15 or later | `ReRun-macOS-arm64.zip` |

- **Linux, Steam Deck**: make the file executable (its properties, or `chmod +x`) and start it. On a Steam Deck do this in Desktop Mode. Settings → Add to Steam
  puts ReRun among your games, also for Game Mode.
- **Windows**: unpack the whole folder somewhere you can write, not into Program Files, and start `ReRun.exe`. The program is not signed, so Windows may warn the first time:
  More info → Run anyway. Everything stays in this folder: the game, your saved games and the settings.
- **Android**: open the file and allow the installation. The phone needs a 64-bit ARM processor. Copy your disc image to it first.
- **Mac**: unpack the file and move ReRun into your programs. It is not notarized by Apple, so the first start is refused. Then go to System Settings → Privacy & Security
  and choose Open Anyway.

In the launcher choose **Install**, show it your copy, then **Play**. A controller, the keyboard, the mouse or a finger is enough for all of it.

The launcher looks for a new version when it starts and installs it if you say yes. You can turn that off in the settings. On Android it opens the page
with the new file, which you install over the old one. Saved games and the installed game stay.

## What is different from the original

- As many pictures a second as your screen shows. The game itself still runs at its 30 steps a second, so nothing gets faster.
- Any window size, from 4:3 to 32:9, in any resolution.
- **Overdrive rules**, as in the PlayStation 2 and HD versions, or the **original Xbox rules**. With the Overdrive rules there are stunts, dodges and a turbo boost. Both work with every copy.
- One look for all copies, that of the HD version. The lighting and the lettering can be set back to the original ones.
- Three events that were never finished in the original or are in no menu there: 52 Pickup, Team Gate Relay and Team Smack Attack.
- The achievements of the HD version, whichever copy you have.
- Keyboard, mouse and all controllers can be set as you like, and the game shows the buttons of the one you hold.
- 15 languages in the menus.

What stays: the driving, the weapons, the damage, the ten drivers, the arenas and the films. Who plays with the original Xbox rules gets the Xbox game, with all its oddities.

## Playing together

**On one screen**: up to four players, each with a controller. One of them can have the keyboard.

**Online** goes through [WarriorSpy](https://github.com/FridiNaTor1/WarriorSpy), our own server. Choose Online games in the menu and make an account there: a name and a password are enough.
Everybody plays with everybody: Linux, Windows, Android and Mac, whichever copy is installed. Only rooms with Boss Bash or the new weapons are closed to players who have the Xbox version
alone; the list marks the rooms with a * that are open to all.

- **Rooms**: up to 64 players, also with a password. Computer drivers fill the empty places if the host wants it.
- **Tournaments**: the three arenas of one world in a row, and all points count. If the first place is shared after the third, a last match decides, and there everybody can still win.
- **Teams**: 2 to 16 teams of up to four players.
- **Parties**: invite friends, and you go into games together and are in one team.
- **Time limit**, if the host sets one: when it is over the best score wins. In a Flag Rally nobody comes back from then on, and the last one left wins.

All weapons and arenas are open online. Offline you win them one by one, and playing online does not change that. Your account keeps your profile and your achievements, also for your other devices.

Everybody in a match needs the same version of ReRun. The server asks for the newest one.

## Discord

Looking for people to play with, have a question or an idea? Join the conversation on the **WarriorSpy Discord**: [discord.gg/yAqEFXQV2f](https://discord.gg/yAqEFXQV2f)

## Controls

These are the usual ones for the Overdrive rules. Options → Controls changes them and has the buttons of the first Xbox version too.

| | Keyboard | Controller (Xbox names) |
|---|---|---|
| Accelerate, brake and reverse | W, S | right trigger, left trigger |
| Steer | A, D or the arrows left and right | left stick |
| Nose down, nose up in the air | arrows up and down | left stick |
| Weapon you found | Space | A |
| Your own weapon | left Ctrl | B |
| Turbo boost | left Shift | X |
| Flip, hop | I, K | right stick up, down |
| Dodge to the left, right | J, L | right stick left, right, or LB, RB |
| Taunt, horn | T, F | Y, left stick pressed |
| Radar | R | right stick pressed |
| Camera | C | View |
| Pause | Escape | Menu |

F1 shows the controls during a match. Alt+Enter changes between window and whole screen. Phones have buttons on the screen, which go away when you use a controller.

## What does not work well yet

It has been played most on Linux.

- **Windows** has been played online too, but on few computers so far.
- **Mac**: the program is built and checked automatically, but nobody has played it yet. If you try it, tell us how it goes, and add a [report](#when-something-goes-wrong) if something is wrong.
- **Android** has been tried on few devices.
- **Phones** can join rooms of up to 16 players. Older phones may be too slow for full matches: lower Options → Display → Render Scale.
- **The host's line** sends about 2 Mbit/s with 8 players and 4.5 Mbit/s with 16, each at a device of their own; every further device adds to it.
- **More than 16 players** need a fast computer and a good line at the host. A Flag Rally with very many players can last very long. Set a time limit.
- Nobody can join a match that is running. Who comes late waits in the room for the next one.
- Players in different parts of the world will feel the distance.
- There are no mods yet.

## Watching a match again

Options → Replays lists your last matches, 30 on this device and 30 online, the newest first. What you choose to keep stays there until you delete it, all others make room for new ones.

| | Controller | Keyboard |
|---|---|---|
| Stop and go on | A or START | Enter |
| 10 seconds back or ahead | ← → | ← → |
| Slower or faster, from a quarter to four times | ↓ ↑ | ↓ ↑ |
| Another player | LB RB | Q E |
| Near, normal, far or from above | your button for the view | your key for the view |
| Leave | B | Esc |

With a mouse or a finger: tap the picture to bring the bar back, then tap what you want, also anywhere on the line with the time.

A replay is the match itself, played again with the same hands, not a film. So it needs the version of the game with which it was played (Xbox, PlayStation 2 and so on). If you have several installed,
ReRun takes the right one by itself. An update that changes how the cars drive can make older matches impossible to show. ReRun tells you then.

## When something goes wrong

ReRun keeps recordings of your last matches, also of those that ended badly. With one of them we can see exactly what you saw. Open an
[issue](https://github.com/FridiNaTor1/ReRun/issues), say what happened, on which system and with which copy of the game, and add a report:
in the launcher, About → Save report. On Android the system then asks which program shall have it. When the game has broken off, the launcher asks for it by itself. The report is one ZIP file with the logs of the
last ten runs, the trace of a crash, the settings and the last recordings. It has no files of the game, no passwords and no addresses. The recordings in it
have no players' names. Without the launcher's window: `rerun-launcher --report`, on Windows `ReRun.exe --report`.

What is in it can also be sent by itself:

- the newest file from the folder `matches`, if it was in a match. This one has the names of all who played, and an issue is public,
- `game.log` and `launcher.log`, with `game-1.log` for the run before and so on up to `game-9.log`,
- `game-crash.txt`, if there is one.

| | Folder |
|---|---|
| Linux | `~/.local/share/ReRun`, the recordings in `profiles/matches` |
| Windows | the folder of ReRun itself, the recordings in `profiles\matches` |
| Mac | `~/Library/Application Support/ReRun`, the recordings in `profiles/matches` |
| Android | cannot be opened. About → Save report hands the report to the program you choose |

The launcher opens it for you: About → Saved games. A recording holds the setup of the match, the players' names and what they pressed, and nothing else.
Never send files of the game itself.

## Building it yourself

See [BUILDING.md](BUILDING.md).

## Licence

ReRun is free, under the [MIT licence](LICENSE). What others have made, such as fonts and the pictures of the buttons, keeps its own licence: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

ReRun is made by fans. It has nothing to do with Pseudo Interactive, Finish Line Games, Electronic Arts, Microsoft, Sony or anybody else who made, sold or owns Cel Damage, and none of them has
approved it. Cel Damage, its name, its logo and the pictures of its achievements belong to their owners and are not under the MIT licence.
