"""Read the text of PicoDeck's yes/no dialog (ui_confirm) from a screenshot.

It is drawn in the built-in 6x8 font at a fixed place (src/os/ui.c), so each
cell is compared with the glyphs in src/fonts/font_6x8.c.
"""

from __future__ import annotations

import io
import re
from pathlib import Path

from PIL import Image

_FONT = Path(__file__).resolve().parents[2] / "src" / "fonts" / "font_6x8.c"
_BORDER = (80, 100, 150)  # ui.c DLG_BORDER
_X, _COLS, _TOP, _LINE = 20, 43, 14, 12  # DLG_X, DLG_COLS, first line, spacing


def _glyphs() -> dict:
    rows = re.findall(r"\{((?:0x\w\w,?){8})\}", _FONT.read_text())
    assert len(rows) == 95, len(rows)
    return {tuple(int(v, 16) & 0xFC for v in r.strip(",").split(",")): chr(0x20 + i)
            for i, r in enumerate(rows)}


def dialog_text(png: bytes) -> str | None:
    """The question, its line breaks and runs of spaces as single spaces; None
    if no dialog is open.  A cell that is no character reads as U+FFFD."""
    im = Image.open(io.BytesIO(png)).convert("RGB")
    px = im.load()

    def border(y):
        return all(abs(a - b) <= 8 for a, b in zip(px[_X, y], _BORDER))

    edge = [y for y in range(im.height) if border(y)]
    if not edge or not border(im.height // 2):
        return None
    glyphs, lines = _glyphs(), []
    # The last 30 rows are the space and the key hints under the text.
    for y in range(edge[0] + _TOP, edge[-1] - 30, _LINE):
        line = ""
        for x in range(_X + 10, _X + 10 + _COLS * 6, 6):
            cell = tuple(sum(0x80 >> c for c in range(6) if px[x + c, y + r][0] > 128)
                         for r in range(8))
            line += glyphs.get(cell, "\ufffd")
        lines.append(line)
    return " ".join(" ".join(lines).split())
