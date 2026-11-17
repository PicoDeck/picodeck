---
title: "Opening Files"
---

An app can ask the firmware to open a file in whichever app opens its type, and get control back when that app ends. The File Manager does this when you press Enter on a file; any app can, with [`picocalc.sys.open`](API-System-and-Config.md#picocalcsysopenpath--opts).

## How opening works

1. Your app calls `picocalc.sys.open(path)`. Save your place first (below).
2. The firmware checks that your app could read the file itself, then works out which app opens it. If it has to ask, it shows the "Open with…" list over your app. Esc there cancels: `sys.open` returns `false, "cancelled"` and your app goes on.
3. Once an app is chosen, your app ends the way Exit App ends it: the Lua state closes and everything it had open is torn down. `sys.open` never returns.
4. The firmware starts the chosen app with the file's path in `APP_FILE`, and access to that file and its folder.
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

On top of its own permissions, an app opened with a file may read the file's folder (the files in it, not subfolders) and write the file itself; an app with `root-filesystem` already has more. The grant is for that launch only. Details: [Opened files](Global-Variables-and-Permissions.md#opened-files).

## The caller check

`sys.open` refuses a path the asking app could not read itself (`false, "permission denied"`), before it looks at the file at all, so a refused app learns nothing about it. A sandboxed app can only hand over files in its own folders (or those it was itself given), so it cannot use another app to read `/data/<another app>/`. An app with `root-filesystem`, such as the File Manager, can open anything.

The other refusals are `"bad path"` (not an absolute path, or one with `..`), `"not found"`, `"not a file"` (a folder), `"no app opens files without an extension"`, and `"out of memory"`. The full list is in the [API reference](API-System-and-Config.md#picocalcsysopenpath--opts).
