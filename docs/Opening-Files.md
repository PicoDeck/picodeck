---
title: "Opening Files"
---

An app can ask the firmware to open a file in whichever app opens its type, and get control back when that app ends. The File Manager does this when you press Enter on a file; any app can, with [`picocalc.sys.open`](API-System-and-Config.md#picocalcsysopenpath--opts).

## How opening works

1. Your app calls `picocalc.sys.open(path)`. Save your place first (below).
2. The firmware checks that your app could read the file itself, then works out which app opens it. If it has to ask, it shows the "Open with…" list over your app. Esc there cancels: `sys.open` returns `false, "cancelled"` and your app goes on.
3. Once an app is chosen, your app ends the way Exit App ends it: the Lua state closes and everything it had open is torn down. `sys.open` never returns.
4. The firmware starts the chosen app with the file's path in `APP_FILE`, and access to that file and its folder (below).
5. When that app ends, for whatever reason (it returns, the player picks Exit App, or it crashes and its error screen is dismissed), the firmware starts your app again with `APP_RETURNED = true`. You don't pass through the launcher's home screen.

An app started from the launcher returns to the launcher, as always.

```lua
-- A file list that opens the selected file, and comes back to it.
local place = picocalc.config.get("selected", 1)

local function open_selected(path)
    picocalc.config.set("selected", place)  -- save your place first
    picocalc.config.save()
    local ok, why = picocalc.sys.open(path)
    -- Only reached when nothing was opened.
    picocalc.ui.toast("Cannot open: " .. why)
end

if APP_RETURNED then
    -- Back from the app that opened the file: restore the screen as it was.
end
```

## Declaring the types your app opens

An app lists the extensions it opens in `app.json` (see [`opens`](App-Json-Reference.md#opens)):

```json
"opens": ["mp3", "wav", "qoa"]
```

Only apps the launcher lists can open files. Hidden apps (`/apps/.test`, `/apps/.dev`) never do; to try a handler during development, start it with a file from the dev console instead (`launch-file <app> <path>`, [Simulator and Testing](Simulator-and-Testing.md)).

The launcher reads `opens` at its app scan (at boot, and after an app that may have changed `/apps`), so a newly installed handler counts from then on.

## How the app is chosen

The firmware keeps your choices in `/system/file-types.json`, per extension: the default app, if you chose one, and the apps it has already shown you for that type. Apps never write it. A missing or damaged file means "no choices made", never an error.

The first time the scan finds a type with no entry, it records every app that opens it as already shown, without asking. Then, when a file is opened:

1. **No app opens the type:** a toast says "No app opens .xyz files. The App Store may have one.", and `sys.open` returns `false, "no app opens .xyz files"`. Your app goes on.
2. **A default is set, the app is still installed, and every app that opens the type has been shown before:** the default opens it.
3. **A default is set, but an app installed since then also opens the type:** "Open with…" comes up once, with "Always use" ticked and the new app marked `new`. Whatever you pick, or Esc, records the new app as shown, so it does not ask again for it. Esc also cancels this open.
4. **No default, and exactly one app opens the type:** that app opens it, without asking and without saving a default.
5. **No default, and several apps do:** "Open with…" comes up with "Always use" ticked.

If the default app has been removed, the type behaves as if no default were set.

`sys.open(path, {ask = true})` always shows the list (for an "Open with…" command), with "Always use" unticked.

### "Open with…"

The list shows the file name under its title and one row per app that opens the type, the current default first. A row is tagged `default`, `new` (case 3 above) or `from the store` (an app whose id is not under `net.picodeck.` or `com.picocalc.`).

| Key | Does |
|-----|------|
| Up / Down (D-pad) | Move (wrapping) |
| Enter (pad A) | Open with the selected app |
| Space | Tick or untick "Always use this app for .ext" |
| Esc (pad B), the system menu key | Cancel |

With "Always use" ticked, the app you pick becomes the type's default.

## Default apps

Settings → Default apps shows and changes the choices above (they live in `/system/file-types.json`). It has two tabs, switched with Left/Right or Tab.

- **By type** lists every file type an app opens, as `.ext`, what it is, and the app that opens it (`ask` when there are several apps and no default). Enter opens the "Open with…" list for the type (titled "Default for .ext"): the app you pick becomes the default, and the apps shown count as seen, so none is offered again as new. Del clears the default (back to the automatic choice).
- **By app** lists each app with the types it opens (`Name: ext, ext, ...`). It is view only. Run script is listed too, with `lua`.

Esc goes back; the system menu key closes the whole menu, including from the list. The page works inside a running app as well, with the same list. A choices file that cannot be read keeps the page shut ("Could not read the default apps"): the page never saves over it.

## Returning

The firmware keeps a list of the apps to return to, 4 deep, in RAM only: after a reboot or a firmware crash you land in the launcher. An opened app can open further files; each step adds one entry, and when the list is full the oldest is dropped. If an app in the list has been removed meanwhile, the next one down is used, and the launcher is always at the bottom.

Two things end a chain early and go straight back to the launcher:
- **The system menu key**, pressed while one app hands over to the next.
- **Apps that keep opening each other**: 8 opens in a row, each made within 2 seconds of its app's start with no key or button pressed in that app (an app that calls `sys.open` as soon as it starts, every time). The firmware shows "Stopped: apps kept opening each other" and records it in `/system/error.log`. An open the player asked for, with a key pressed in that app, is never counted, however quick. Open files in answer to the player, not unconditionally at start.

An app returned to is started afresh (a new Lua state, as at any launch) with:

| Global | Value |
|--------|-------|
| `APP_FILE` | The file it was itself opened with, or `nil` |
| `APP_RETURNED` | `true` |

An app opened with a file gets `APP_FILE` (the file's canonical absolute path) and `APP_RETURNED = false`. Started from the launcher, both are `nil` and `false`. See [Global Variables](Global-Variables-and-Permissions.md#global-variables).

**Save your place before calling `sys.open`.** Nothing of your app survives it: no Lua state, no open files, no sound. Write what you need to restore (the folder, the selection, the scroll position) to your data folder or `picocalc.config` first, and read it back when `APP_RETURNED` is `true`. Audio stops whenever an app ends, so a player that opens another file stops playing.

## What the opened app may touch

On top of its own permissions, an app opened with a file may always read the file and its folder (the files in it, not subfolders). It may also write the file, but only when the app that asked could write that file itself: the File Manager, with `root-filesystem`, can write anything, so the apps it opens files in can save them. A file the asking app could only read (one in its own app folder, or a file next to the one it was itself opened with) is read-only to the opened app. So an app can never hand on more than it has. An editor opened with a file should check before it offers to save (`fs.open(APP_FILE, "a")` returns `nil, "permission denied"` for a read-only file) and offer to save a copy in its data folder instead. An app with `root-filesystem` already has more; nothing changes for it. The grant is for that launch only, and an app returned to gets back exactly what it had. Details: [Opened files](Global-Variables-and-Permissions.md#opened-files).

## Lua files: Run script

A loose `.lua` file opens with the firmware's own **Run script** handler. It is listed in "Open with…" like an app and is the default for `lua` unless you pick another. It runs the script as a small app of its own.

**Only an app with `root-filesystem` can run a script**, in practice the File Manager. A sandboxed app could otherwise write a `.lua` file in its own data folder and open it: the script would run as `script.<name>` with that name's data folder, which may belong to the owner's own script of that name, so it would reach files the app never could. For a sandboxed caller Run script is not offered at all: it is never the default and never listed. If an editor or another app opens `lua` files, `sys.open` uses that; if none does, it returns `false, "running a script needs root-filesystem"`. Because of the same rule, no app may have an id starting with `script.`: the launcher refuses one ("the id prefix script. is reserved for Run script") and it opens no files.

A script:

- **Files.** The script may read the files in its own folder (not subfolders, so `require` finds only siblings: `require("util")` works, `require("lib.deep")` does not), read and write its data folder `/data/script.<name>`, and read `/system/lib`. Nothing else on the card. `APP_DIR` is the script's folder, `APP_ID` is `script.<name>` and `APP_FILE` is `nil`.
- **Requirements.** None. A script that needs more (the whole card, sysconfig) gets an `app.json` and becomes an app folder.
- **Network.** A script is like any app without `http`: WiFi isn't switched on for it, but it can use `picocalc.network.http`, `picocalc.tcp` and `picocalc.wifi` if WiFi is already connected.
- **Identity.** `<name>` is the file name without `.lua`, with every character outside letters, digits, `.`, `_` and `-` turned into `_` (so is a leading `.`, the second dot of a `..`, and a trailing `.`: `a..b.lua` gives `script.a._b`), in lower case. To run as a script the file name is at most 63 characters and its folder at most 127 (an editor still opens longer ones). Two scripts with the same name in different folders share one data folder `/data/script.<name>`. If an installed app already has the id `script.<name>`, `sys.open` refuses (`false, "an installed app already has the id script.<name>"`).
- **Saved LLM Chat programs** open this way from the File Manager, but a program that uses its `programs/<name>.data/` folder won't find it there.

## App folders

A folder that holds `app.json` plus `main.lua` or `main.elf` opens as that app, wherever it is on the card: the same id, `/data/<id>` folder and `requirements` as if it were installed in `/apps`. It is not added to the launcher's list. It runs with the permissions its own `app.json` asks for, and there is no confirmation: it is the owner's own card.

- **The asking app needs `root-filesystem`** (in practice the File Manager). Otherwise a sandboxed app could write an app folder into its own `/data/<id>/` whose `app.json` asks for `root-filesystem`, open it, and gain access it doesn't have. A sandboxed caller gets `false, "opening an app folder needs root-filesystem"`, for any folder that is an app folder, including its own.
- **The id must be usable.** An id the launcher would refuse (`"invalid app id in app.json"`, or one starting with `script.`: `"the id prefix script. is reserved for Run script"`) is refused by `sys.open` too, before your app ends, with that text and a toast.
- **An id clash is refused.** If an installed app has the same id, `sys.open` returns `false, "an installed app already has the id <id>"` and shows a toast, unless the folder is that installed app's own folder, which simply runs it.
- A folder that is not an app folder is still `"not a file"`.

## The caller check

`sys.open` refuses a path the asking app could not read itself (`false, "permission denied"`), before it looks at the file at all, so a refused app learns nothing about it. A sandboxed app can only hand over files in its own folders (or those it was itself given), so it cannot use another app to read `/data/<another app>/`. An app with `root-filesystem`, such as the File Manager, can open anything.

The other refusals are `"bad path"` (not an absolute path, or one with `..`), `"not found"`, `"not a file"` (a folder that is not an [app folder](#app-folders)), `"no app opens files without an extension"`, and `"out of memory"`. The full list is in the [API reference](API-System-and-Config.md#picocalcsysopenpath--opts).
