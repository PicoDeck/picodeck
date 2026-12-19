#pragma once
#include <stdbool.h>

// =============================================================================
// WiFi setup: the OS's network dialog (network name, then password), shared by
// the system menu (Settings -> WiFi) and apps (picocalc.wifi.setup()).
// =============================================================================

// True when a network name is saved in /system/config.json (wifi_ssid).
bool wifi_setup_is_configured(void);

// Show the dialog over the current screen: the network name pre-filled with
// the saved one, then the password. On confirm, saves both (config_save) and
// starts the join (wifi_connect, which returns at once); returns true. Esc on
// either prompt, or an empty network name, cancels and saves nothing; returns
// false. Keys held as it opens are hidden until released (kbd_hide_held). Draws in the
// built-in font and restores the caller's font and clip (text_input_show);
// the caller redraws its screen afterwards.
bool wifi_setup_run(void);
