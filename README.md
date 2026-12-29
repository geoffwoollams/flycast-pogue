<p align="center"><img src=".github/flycast-pogue.svg" width="128" alt=""></p>

<h1 align="center">flycast-pogue</h1>

<p align="center"><i>Dreamcast games for Pogue.</i></p>

Runs Dreamcast games for [Pogue](https://github.com/geoffwoollams/pogue). It is
[Flycast](https://github.com/flyinghead/flycast) without an interface: no menus, launcher or settings window. The game opens
in a window of its own, with its own name, and the program ends when the game does.

It is one program for 64-bit Linux (glibc 2.35 or later) on x86-64. It needs OpenGL 3.3, and looks best with 4.3. Nearly all games need no BIOS.

## Using it

```
flycast-pogue launch "My Game.gdi" --set widescreen=on
```

It plays disc images (`.gdi`, `.chd`, `.cue`, `.cdi`, or a list of discs, `.m3u`) and finds the other discs of a set by itself. The other
commands and options and the keys are in
[Using it without Pogue](https://github.com/geoffwoollams/flycast-pogue/wiki/Using-it-without-Pogue), and all the settings in [Settings](https://github.com/geoffwoollams/flycast-pogue/wiki/Settings).

`flycast-pogue update` gets the newest release and puts it in place of this one; saves, states and settings stay. Pogue updates
the copy it has by itself.

The menu (save and load state, change disc, volume, screenshot, quit) opens with View+B on a controller or Shift+Esc. F11 or
Alt+Enter goes in and out of full screen.

Games for the console's broadband adapter find each other between computers, on a local network or over a VPN such as Tailscale: start the
same game on both. A firewall has to let UDP ports 47740 to 47747 through. More is in
[Playing together](https://github.com/geoffwoollams/flycast-pogue/wiki/Playing-together).

Memory units, states and `log.txt` live in `~/.local/share/pogue/runnerdata/flycast-pogue/`. Nothing is ever written beside a game. When something goes wrong,
see [Troubleshooting](https://github.com/geoffwoollams/flycast-pogue/wiki/Troubleshooting).

## Compared to Flycast

- Games for the broadband adapter find other computers by themselves, and in Quake III Arena (the American release) one console can run a match that others join.
- A memory unit's file is written beside the old one and then takes its place, so it is never left half written.
- What a disc image is comes from its contents, not from the end of its name.
- Damaged or hostile disc images and saved states, and wrong requests from a game to the drive, are refused without ending the program.
- What arrives over the network is limited, and nobody can take a linked console's place by repeating its greeting.
- Fixed: two copies started at the same moment could share one console's memory, and a saved state that didn't load could leave the game stopped.
- Packed discs (`.chd`) are unpacked ahead, and a saved state is compressed and written while the game goes on.
- Less work for each picture and each sound, and the settings' memory is written only when it changed.

## Thanks

Thank you to flyinghead and the other developers of [Flycast](https://github.com/flyinghead/flycast), and of
[reicast](https://github.com/skmp/reicast-emulator), which it grew from. Thanks too to the developers of
[libchdr](https://github.com/flyinghead/libchdr) and [SDL](https://libsdl.org), to id Software, whose Quake III Arena server code part of this follows, and to
[Redump](https://redump.info) for the names of games.

## Licences

flycast-pogue's own work is under the GNU General Public License 3.0 or later ([LICENSE](LICENSE)). Flycast is under version 2.0 or later, and
the program as a whole under version 3.0. A release has the licences of everything in it in `THIRD-PARTY`, and all the source beside it.

One term is added under section 7(b) of the GPL 3: the attribution **"Based on flycast-pogue by Geoff Woollams,
https://github.com/geoffwoollams/flycast-pogue"** must be kept in every copy, modified version and work based on it. [NOTICE](NOTICE)
says where. It is for flycast-pogue's own work, not Flycast's.

The source of all it is made from is in `upstream/`, as its authors have it but without the parts that aren't built, each under its own
licence. Our changes to it are in `patches/`.

The names of games come from [Redump](https://redump.info).

There is no BIOS or other system software of Sega's in this repository or its releases, and no games. Dreamcast is a trademark of Sega,
which has no part in this project.
