/* Copy to local_config.h (gitignored) and fill in. The build fails without it. */
#pragma once
#define WIFI_SSID "your-ssid"
#define WIFI_PSK "your-wpa2-passphrase"
#define OTA_TOKEN "long-random-string" /* sent as X-Token to POST /api/ota */
