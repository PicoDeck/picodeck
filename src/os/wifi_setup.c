// wifi_setup.c — the OS's WiFi network dialog (see wifi_setup.h).

#include "wifi_setup.h"

#include <stdio.h>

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

  if (!text_input_show("WiFi Settings", "Network (SSID):", saved_ssid, ssid,
                       sizeof(ssid)) ||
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
