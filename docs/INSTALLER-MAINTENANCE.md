# GitHub Pages installer
Enable once in Settings → Pages → Deploy from a branch → main → /docs. The stable URL is https://smarthomewithme.github.io/shwm-ultimea/. Embed the URL in WordPress using a normal Custom HTML block with an optional new-tab fallback. No Suite update required.

The Page presents the Bluetooth integration and dedicated ESP32 options. The latter uses separate flash and local configuration pages so external flashing code does not execute on the Wi-Fi credentials page. The setup page uses Web Serial with no network capability via its CSP. USB access requires a supported browser and a user-selected port.

The release pointer starts disabled. Never set public=true until the exact factory image has passed physical hardware validation and the maintainer has approved public installation. Put the merged factory image at docs/firmware/<version>/firmware.factory.bin and update release.json atomically with the actual SHA-256 and version. Flashing downloads and checks the image before exposing the ESP Web Tools button. No managed BLE Lab enrollment, remote telemetry or firmware tokens are required. The beta source is already public; no firmware binary is distributed yet.

The USB setup currently supports the 0.3.x SHWML protocol starting with 0.3.1. Test any changed protocol and UI together before public activation. The article URL remains unchanged for subsequent releases.

Maintainer test: open `flash.html?test=1` while public=false and select a locally supplied exact candidate bundle. The local factory image is checksum-verified; no firmware is served publicly. After flashing, use setup.html. The same browser engine is used for the eventual public installation.
