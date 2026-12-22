---
title: "Running UF2 Programs"
---

PicoDeck can start other PicoCalc firmware from its launcher: the `.uf2` files you would otherwise flash in place of PicoDeck. PicoDeck stays in place, and comes back when the board restarts.

Several programs [have been tried](#programs-tried). Others may work.

**A UF2 program is not a PicoDeck app.** It runs without PicoDeck: there is no sandbox and no system menu, and it can read, change and delete everything on the SD card. That includes the WiFi password, which PicoDeck keeps on the card in `/system/config.json`. Run only programs you trust, and keep a copy of what matters on the card.

PicoDeck write-protects its own part of the flash before it starts a program. That guards against accidents, not against a program that sets out to defeat it.

## Add a program

Put the file in either place, then find it in the launcher, marked **UF2**. It is on the **Tools** tab, unless its `app.json` names another category:

- `/pico2-apps/<name>.uf2`: listed under its file name. This is the folder [uf2loader](https://github.com/pelrun/uf2loader) uses, so a card set up for it works as it is. Only the top level is read, not folders inside it.
- `/apps/<dir>/main.uf2`: an app folder, which can also have an [`app.json`](App-Json-Reference.md) with a name and category, and an icon. A `main.elf` or `main.lua` in the same folder is started instead.

The launcher lists 64 entries at most, apps and UF2 programs together.

## Start it

The first time, PicoDeck checks the file and asks before it runs it. Answer **Enter** for yes, **Esc** for no. Nothing has changed until you say yes. PicoDeck then copies the program into flash memory and starts it. That takes a few seconds, or about 20 for a program that [keeps saved files](#programs-that-save-files) there.

The copy is only needed the first time: after that, the program starts without a question. If its file has changed, PicoDeck asks and copies the new one.

Flash memory has room for two programs. A third replaces one of them: the one copied longest ago, but a program that [keeps saved files](#programs-that-save-files) only if both do. For any other program nothing is lost by that: the file is still on the card, and PicoDeck asks and copies it again when you next start it.

## Programs that save files

Many programs save to the SD card. Those files are ordinary files on the card, and nothing here applies to them.

Some save to the Pico's own flash instead: their settings, or a small disk of their own. PicoDeck runs these too, if they save with the Pico SDK's standard functions. When it copies such a program, it adapts the copy so that everything it saves stays in that program's own 4 MB of flash. The file on the card is not changed. The question before the first start says that the program keeps its saved files in flash memory.

The saved files are still there each time you start the program, and after an update of PicoDeck. They are erased:

- **when another program takes its place.** That happens only when both places hold programs with saved files. PicoDeck names the program that would go, and says that its saved files will be erased;
- **when its own `.uf2` file changes**, for example to a newer version. PicoDeck says so before it copies the new one.

Answer **Esc** and nothing is erased. **There is no backup**: PicoDeck cannot copy these files to the card, and erased files cannot be brought back. If the program can copy its files to the card itself, do that before you say yes.

If you rename or move the `.uf2` file, PicoDeck takes it for another program, which starts without the saved files. They stay under the old name until that copy is replaced.

PicoDeck recognises such programs by the SDK functions they use. One that writes to flash in a way it does not notice could damage the saved files of the other program. PicoDeck itself stays protected.

## Come back to PicoDeck

Unplug USB, then turn the PicoCalc off and on. While USB is connected it keeps the Pico running, so the power switch alone is not enough. The reset button also works, if you can reach it.

A program that restarts the board itself, as Rogue does for a new game, returns to PicoDeck too.

**Before you flash firmware over USB, let PicoDeck start once.** It write-protects its own part of the flash before it starts a UF2 program, and lifts that at its next start. If you go straight from the program to BOOTSEL mode, the protection may still be on, and a `picodeck.uf2` copied then would not take. Start PicoDeck first, or remove all power: USB and the batteries.

## What runs

A program must be:

- built for the **RP2350** (Pico 2) and its Arm cores;
- made for the PicoCalc: PicoDeck does not adapt it to the screen or keyboard;
- 4 MB or smaller;
- one that saves to the SD card, not at all, or to the Pico's own flash [with the SDK's standard functions](#programs-that-save-files).

Everything else is refused, with the reason on the screen:

| What you see | Why |
|---|---|
| `This program is for the RP2040 (Pico 1), not the RP2350.` | It was built for the original Pico. Look for a Pico 2 version. |
| `PicoDeck doesn't recognise how this program saves to flash.` | It writes to the Pico's flash in its own way, or expects a chip larger than 4 MB. PicoDeck cannot be sure to keep those writes away from itself. |
| `PicoDeck doesn't recognise how this program starts.` | It saves to flash, and is put together in an unusual way, so PicoDeck cannot adapt it. |
| `This program is signed or checksummed, so PicoDeck can't adapt it.` | It saves to flash, and would no longer match its own signature once adapted. |
| `This program has no room for the start-up code PicoDeck must add.` | It saves to flash, and leaves no free space at its end. Another version of it may. |
| `This program runs only from RAM, which PicoDeck can't start.` | PicoDeck starts programs from flash only. |
| `This program does not fit in the 4 MB of flash PicoDeck gives it.` | It is too large, or keeps data beyond the first 4 MB. |
| `This program is built for RISC-V. PicoDeck runs only Arm programs.` | Look for an Arm version. |
| `This UF2 file is incomplete. Copy or download it again.` | Part of the file is missing. |
| `Not enough free memory to load this program. Reboot and try again.` | The whole program must fit in free memory while it is checked. |
| `PicoDeck can't protect itself on this flash chip, so it won't run UF2 programs.` | See below. |
| `The flash chip's settings would let a program lift PicoDeck's write protection, so it won't run UF2 programs.` | The chip is the right one, but one of its settings makes some programs rewrite the write protection. Turn the PicoCalc off with USB unplugged, then try again. If the message comes back, the setting is permanent. |

PicoDeck runs UF2 programs only on a board with a **W25Q128** flash chip, because it relies on that chip's write protection.

## Programs tried

On a real PicoCalc:

| Program | Result |
|---|---|
| Rogue | Plays. |
| Frotz | Runs. It looks for its stories in `/Stories` on the card. |
| MicroPython (1.27 preview) | Runs, over USB too, and its saved files are still there the next time. |
| NES (PicoCalc_NES v1.0) | Starts and reads a FAT32 card; no game was tried. It looks for `.nes` files at the top of the card, and without one stops after three `[OK]` lines. It cannot read exFAT. |
| PicoCalcTRS | Starts, and asks for files it needs. |
| umac | Starts, and asks for a disk image. |
| Fuzix v1.1 | Starts. Its text goes to the screen with USB unplugged, and to the computer over USB otherwise. It needs its own disk partition on the card, which was not tried: without one it stops with `panic: no root`. |
| Pico Shell (pshell) | Did not work: it hangs when it formats its storage. It does the same without PicoDeck on the PicoCalc used here. |
| BareMSX | Did not work: the screen stays black. It does the same without PicoDeck on the PicoCalc used here. |

PicoDeck refuses these, because they save to flash in a way it doesn't recognise: PicoMite 6.00.02 RC23, SMS Plus 0.2 and Picoware.

Many programs need their own files on the card. A "file not found" message once a program is running comes from that program, not from PicoDeck: its own instructions say what to copy, and where.

## If it does not work

- **The screen stays blank with USB connected.** Some programs send their text to a computer over USB when one is connected. Fuzix looks for one for up to 5 seconds as it starts. Return to PicoDeck, unplug USB, start the program again and wait about 10 seconds.
- **The program cannot read the card.** PicoDeck reads FAT32 and exFAT cards, but some programs read only FAT32. PicoDeck says so when it asks to run the program, if your card is exFAT. Back up the card and format it as FAT32.
- **The screen stays blank without USB too, or the program hangs.** Return to PicoDeck as above. The program may need different hardware, or have a fault of its own.
- **PicoDeck comes back with `Cannot run UF2 program:`.** The reason is under it, and in `/system/error.log` as [`GUEST FAILED`](Crash-Logging-and-Watchdog.md#errorlog).
