# GitHub Pages installer
Settings → Pages → Deploy from a branch → main → /docs. The stable URL is https://smarthomewithme.github.io/shwm-ultimea/. WordPress embeds this URL with the serial allow attribute; direct top-level fallback is available. No Suite update is needed.

Both installation methods share the model database. The dedicated ESP32 firmware is delivered through the checked release pointer. Wi-Fi setup runs on a separate document, with a network-blocking CSP; no external flashing code runs in the credentials document.

To update firmware, place the merged factory image at docs/firmware/<version>/firmware.factory.bin and update release.json atomically with the actual SHA-256 and version. Do not activate incompatible or unverified builds. The 0.3.2 build passed compilation, binary validation and mocked USB setup tests. Physical validation on the owner's ESP32 remains pending. Do not claim hardware-tested until accepted.

The USB setup currently supports the 0.3.x SHWML protocol starting with 0.3.1. Test any changed protocol and UI together before activation. The article URL remains unchanged.

Firmware 0.3.2 adds a local `WIFI_SCAN` command to the dedicated ESP32 controller. The Wi-Fi list comes only through the authorized USB session, uses a bounded SSID-only list and restores the controller's previous connection state. A scan can briefly interrupt Wi-Fi. Firmware 0.3.1 still supports manual SSID entry. The password visibility button reveals only the text entered in this browser session; it does not read stored credentials from the ESP32 and keeps it masked in the current browser form after saving. It clears on SSID change, reconnect, close or pagehide. The release pointer is bound to the compiled 0.3.2 merged factory binary and its SHA-256. The 0.3.1 binary is retained for recovery; physical acceptance remains pending.
