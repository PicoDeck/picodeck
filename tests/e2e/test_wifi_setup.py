"""picocalc.wifi.isConfigured() / picocalc.wifi.setup(): an app opens the OS's
WiFi dialog (the system menu's: network name, then password), which saves
both to /system/config.json and joins. The app never sees the password.

The card starts with no /system/config.json, as a fresh device does.
"""
import json
import time
from pathlib import Path

from helpers import stage_lua_app

APP = "wifi_setup_probe"
CODE = """
local wifi = picocalc.wifi
picocalc.sys.log("CFG " .. tostring(wifi.isConfigured()))
local ok = wifi.setup()
picocalc.sys.log("SETUP " .. tostring(ok))
picocalc.sys.log("CFG " .. tostring(wifi.isConfigured()))
"""


def _launch(sim) -> int:
    stage_lua_app(Path(sim.sd_card_path), APP, CODE, requirements=["http"])
    seq = sim.get_log_buffer(tail=1).get("next_seq", 0)
    sim.launch_app(APP)
    sim.wait_for_log(r"^CFG false$", timeout=10, since_seq=seq)
    time.sleep(0.5)  # the dialog is up
    return seq


def _type(sim, text: str):
    for ch in text:
        sim.keypress(ch)
        time.sleep(0.05)
    sim.wait_input_consumed(sim.keypress("enter")["input_seq"])
    time.sleep(0.3)


def _config(sim) -> dict:
    path = Path(sim.sd_card_path) / "system" / "config.json"
    return json.loads(path.read_text()) if path.exists() else {}


def test_setup_saves_the_network(simulator):
    sim = simulator
    seq = _launch(sim)
    _type(sim, "HomeNet")
    _type(sim, "secret")
    sim.wait_for_log(r"^SETUP true$", timeout=10, since_seq=seq)
    sim.wait_for_log(r"^CFG true$", timeout=10, since_seq=seq)
    cfg = _config(sim)
    assert cfg.get("wifi_ssid") == "HomeNet", cfg
    assert cfg.get("wifi_pass") == "secret", cfg


def test_cancel_saves_nothing(simulator):
    sim = simulator
    seq = _launch(sim)
    sim.keypress("esc")
    sim.wait_for_log(r"^SETUP false$", timeout=10, since_seq=seq)
    lines = [l.get("text", "") for l in sim.get_log_lines(seq)]
    assert lines.count("CFG false") == 2, lines
    assert "wifi_ssid" not in _config(sim)


def test_an_empty_network_name_saves_nothing(simulator):
    """Enter on an empty name is a cancel: saving "" would leave WiFi unable
    to join, or wipe a working network from Change WiFi."""
    sim = simulator
    seq = _launch(sim)
    sim.keypress("enter")
    sim.wait_for_log(r"^SETUP false$", timeout=10, since_seq=seq)
    assert "wifi_ssid" not in _config(sim)
