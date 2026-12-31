# GitHub Pages installer
Settings → Pages → Deploy from a branch → main → /docs. The stable URL is https://smarthomewithme.github.io/shwm-ultimea/. WordPress embeds this URL with the serial allow attribute; direct top-level fallback is available. No Suite update is needed.

Both installation methods share the model database. The dedicated ESP32 firmware is delivered through the checked release pointer. Wi-Fi setup runs on a separate document, with a network-blocking CSP; no external flashing code runs in the credentials document.

To update firmware, place the merged factory image at docs/firmware/<version>/firmware.factory.bin and update release.json atomically with the actual SHA-256 and version. Do not activate incompatible or unverified builds. The first 0.3.1 build passed compilation and binary validation; the article remains a draft pending physical validation on the owner's ESP32. Do not claim hardware-tested until accepted.

The USB setup currently supports the 0.3.x SHWML protocol starting with 0.3.1. Test any changed protocol and UI together before activation. The article URL remains unchanged.
