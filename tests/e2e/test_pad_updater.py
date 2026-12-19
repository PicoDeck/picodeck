"""apps/updater read from the gamepad, offline. With no saved network, A opens
the OS WiFi dialog (B, or Esc, cancels it) and B then exits. With a saved
network that never joins (WiFi pinned to "connecting"), A waits for the join
and gives up with "WiFi not connected". The download and install screens need
the network and a signed release, so they are not driven here."""
import json
import time

import pytest

from pad_apps import (finish, finish_key, launch, mark, press, region,
                      set_wifi, tap)

pytestmark = pytest.mark.sd(fixtures=[], reserve=1)

NOT_CONNECTED = r"^UPDATER: WiFi not connected$"
SETUP = r"^UPDATER: WiFi setup$"
WIFI_WAIT_S = 20  # apps/updater/main.lua WIFI_WAIT_MS
MESSAGE = (0, 100, 320, 150)  # draw_main's message lines


@pytest.fixture
def configured(sim_factory, test_sd_card):
    """A simulator whose card has a saved network."""
    (test_sd_card / "system").mkdir(parents=True, exist_ok=True)
    (test_sd_card / "system" / "config.json").write_text(
        json.dumps({"wifi_ssid": "TestNet"}))
    return sim_factory(test_sd_card)


def test_updater_offers_setup_with_no_saved_network(simulator):
    sim = simulator
    set_wifi(sim, "connecting")
    seq = mark(sim)
    launch(sim, "updater")
    press(sim, "a")
    sim.wait_for_log(SETUP, timeout=10, since_seq=seq)
    time.sleep(0.3)
    press(sim, "b")  # cancels the dialog
    finish(sim)


def test_updater_enter_and_esc_still_work(simulator):
    sim = simulator
    set_wifi(sim, "connecting")
    seq = mark(sim)
    launch(sim, "updater")
    tap(sim, "enter")
    sim.wait_for_log(SETUP, timeout=10, since_seq=seq)
    time.sleep(0.3)
    tap(sim, "esc")  # cancels the dialog
    finish_key(sim, "esc")


def test_updater_waits_for_wifi_then_gives_up(configured):
    """The launcher's join may still be running when A is pressed."""
    sim = configured
    set_wifi(sim, "connecting")
    seq = mark(sim)
    launch(sim, "updater")
    press(sim, "a")
    time.sleep(5)
    texts = [l.get("text", "") for l in sim.get_log_lines(seq)]
    assert "UPDATER: WiFi not connected" not in texts, texts
    sim.wait_for_log(NOT_CONNECTED, timeout=WIFI_WAIT_S + 10, since_seq=seq)
    finish(sim)


def test_updater_says_it_could_not_connect(configured):
    """After the wait gives up, the main screen says the saved network did not
    connect and offers to change it, not "Press A to check" again."""
    sim = configured
    set_wifi(sim, "connecting")
    seq = mark(sim)
    launch(sim, "updater")
    first = region(sim, MESSAGE)
    press(sim, "a")
    sim.wait_for_log(NOT_CONNECTED, timeout=WIFI_WAIT_S + 10, since_seq=seq)
    time.sleep(0.5)
    assert region(sim, MESSAGE) != first, \
        "the main screen did not change after the join failed"
    finish(sim)


def test_updater_x_changes_a_saved_network(configured):
    sim = configured
    set_wifi(sim, "connecting")
    seq = mark(sim)
    launch(sim, "updater")
    press(sim, "x")
    sim.wait_for_log(SETUP, timeout=10, since_seq=seq)
    time.sleep(0.3)
    press(sim, "b")  # cancels the dialog
    finish(sim)
