"""Phase 0 of opening files: time the two legs of the open-and-return trip.

The trip itself cannot run yet, so this measures its legs with the firmware
as it is: one app exits, the next starts and draws its first frame. The host
launches the second app as soon as it sees the first one's `exited` line,
which overstates the cost by the USB round trip and the launcher's <=16 ms
poll, so it is a conservative check. That launch is a bare `launch` command:
`launch_app` first reads /system/error.log and asks `status` twice, which
added ~1.5 s to every leg on the device. Device only (hardware marker).
"""

from __future__ import annotations

import io
import re

import pytest

pytestmark = pytest.mark.hardware

BUDGET_MS = 1500
FIRMWARE_MS = 1000   # the firmware's part alone; over this, revisit the design

# Caller stand-in: lists a folder and draws two panels, like the File Manager.
TRIP_CALLER = """
local sys, d, fs = picocalc.sys, picocalc.display, picocalc.fs
sys.log("TRIP start " .. sys.getTimeMs())
local names = fs.listDir("/apps") or {}
d.clear(0)
for i = 1, math.min(#names, 22) do
  d.drawText(4, 4 + i * 12, names[i].name, 0xFFFF, 0)
  d.drawText(164, 4 + i * 12, names[i].name, 0xFFFF, 0)
end
d.flush()
sys.log("TRIP frame " .. sys.getTimeMs())
sys.log("TRIP exit " .. sys.getTimeMs())
"""

# Handler stand-in: decodes and draws a 320x240 JPEG, like the Media Player.
TRIP_HANDLER = """
local sys, d = picocalc.sys, picocalc.display
sys.log("TRIP start " .. sys.getTimeMs())
local img = picocalc.graphics.image.load(APP_DIR .. "/pic.jpg")
d.clear(0)
img:draw(0, 40)
d.flush()
sys.log("TRIP frame " .. sys.getTimeMs())
sys.log("TRIP exit " .. sys.getTimeMs())
"""


def _jpeg(path) -> bytes:
    """A 320x240 gradient with text, JPEG quality 85; also written to path."""
    from PIL import Image, ImageDraw

    img = Image.new("RGB", (320, 240))
    px = img.load()
    for y in range(240):
        for x in range(320):
            px[x, y] = (x * 255 // 319, y * 255 // 239, 128)
    draw = ImageDraw.Draw(img)
    for i in range(8):
        draw.text((10, 10 + i * 28), f"PicoDeck open trip {i}", fill=(255, 255, 255))
    buf = io.BytesIO()
    img.save(buf, "JPEG", quality=85)
    data = buf.getvalue()
    path.write_bytes(data)
    return data


def _ms(line: str) -> int:
    return int(re.search(r"TRIP \w+ (\d+)", line).group(1))


def _exited(name: str) -> str:
    return rf"App '{re.escape(name)}' exited"


def _warm(target) -> None:
    """Launch each app once, untimed, so the timed runs find a warm SD cache."""
    for name in ("trip_caller", "trip_handler"):
        since = target.log_cursor()
        target.launch_app(name)
        target.wait_for_log(_exited(name), timeout=30, since=since)


def _leg(target, frm: str, to: str) -> dict:
    """Run `frm` to its exit, launch `to` at once; device ms from frm's exit
    to to's start (firmware) and to's first frame (total)."""
    since = target.log_cursor()
    target.launch_app(frm)
    exit_frm = _ms(target.wait_for_log(r"TRIP exit \d+", timeout=30, since=since))
    target.wait_for_log(_exited(frm), timeout=30, since=since)
    since = target.log_cursor()
    target.command(f"launch .test/{to}", timeout=10.0)   # staged hidden
    start_to = _ms(target.wait_for_log(r"TRIP start \d+", timeout=30, since=since))
    frame_to = _ms(target.wait_for_log(r"TRIP frame \d+", timeout=30, since=since))
    target.wait_for_log(_exited(to), timeout=30, since=since)
    return {
        "total": frame_to - exit_frm,
        "firmware": start_to - exit_frm,
        "app": frame_to - start_to,
    }


def test_trip_legs_fit_the_budget(target, tmp_path):
    target.stage_lua_app("trip_caller", TRIP_CALLER, requirements=["root-filesystem"])
    target.stage_lua_app("trip_handler", TRIP_HANDLER,
                         files={"pic.jpg": _jpeg(tmp_path / "p.jpg")})
    _warm(target)                                    # one untimed run of each
    open_leg = _leg(target, "trip_caller", "trip_handler")
    return_leg = _leg(target, "trip_handler", "trip_caller")
    print(f"open leg {open_leg} ms, return leg {return_leg} ms (budget {BUDGET_MS})")
    assert open_leg["firmware"] <= FIRMWARE_MS
    assert return_leg["firmware"] <= FIRMWARE_MS
    assert open_leg["total"] <= BUDGET_MS
    assert return_leg["total"] <= BUDGET_MS
