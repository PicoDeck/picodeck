// wifi_setup.c — the OS's WiFi network dialog (see wifi_setup.h).

#include "wifi_setup.h"

#include <stdio.h>

#include "../drivers/keyboard.h"
#include "../drivers/wifi.h"
#include "config.h"
#include "text_input.h"

bool wifi_setup_is_configured(void) {
  const char *ssid = config_get("wifi_ssid");
  return ssid && ssid[0];
}

bool wifi_setup_run(void) {
  char ssid[CONFIG_VAL_MAX];
  char pass[CONFIG_VAL_MAX];

  const char *saved_ssid = config_get("wifi_ssid");
  if (!saved_ssid)
    saved_ssid = "";

  // An app opens this with Enter (the store's and System Update's A), still
  // down: hide it until released, or its repeats, fresh presses with a '\n'
  // each, answer the network prompt (src/drivers/CLAUDE.md, Hidden keys).
  kbd_hide_held();

  // An empty name is a cancel: saved, WiFi could never join, and from Change
  // WiFi it would wipe a working network.
  if (!text_input_show("WiFi Settings", "Network (SSID):", saved_ssid, ssid,
                       sizeof(ssid)) ||
      !ssid[0] ||
      !text_input_show("WiFi Settings", "Password:", "", pass, sizeof(pass))) {
    printf("[WIFI] setup cancelled\n");
    return false;
  }

  config_set("wifi_ssid", ssid);
  config_set("wifi_pass", pass);
  config_save();
  wifi_connect(ssid, pass);
  printf("[WIFI] setup saved '%s'\n", ssid);
  return true;
}
