<p align="center"><img src="docs/shwm-logo.webp" alt="Smart Home With Me" width="100"></p>

# SHWM ULTIMEA — local soundbar control for Home Assistant

Designed for ULTIMEA soundbars with Bluetooth app control. The integration automatically detects supported features. If your model is not yet fully supported, use our guided setup wizard.

**Home Assistant integration 0.3.2 (HA 2026.12 or newer), browser firmware 0.3.3:** compiled firmware, local Wi-Fi network scanning, and mocked transport tests are available. You can show the Wi-Fi password entered and saved in the current USB setup session without reading stored credentials from the ESP32. The 0.3.2 Wi-Fi scan timeout was reproduced on a physical ESP32; 0.3.3 corrects the upstream scan filtering and completion handling. Physical acceptance of the corrected build is pending. Use a spare ESP32.

This independent community project is not affiliated with ULTIMEA. The original owner-tested Aura A30 V49 profile is our starting point. The current model registry covers 24 names with 12 evidence-scoped control profiles; support varies with the model, firmware and function.

## Choose a connection method

* Dedicated classic ESP32 DevKit/WROOM-32: copy [esphome/example.yaml](esphome/example.yaml), complete local secrets from [the example](esphome/secrets.example.yaml), compile using ESPHome Device Builder. Add via the native ESPHome integration.
* Existing active Bluetooth proxy or HA Bluetooth adapter: copy `custom_components/shwm_ultimea` into Home Assistant's configuration directory, restart HA and add SHWM ULTIMEA. Select Bluetooth. For dedicated nodes, choose ESP32 instead and select the native ESPHome device.

The Bluetooth integration now exposes dedicated model-qualified input and sound-mode selectors. Power and mute remain available through the existing media player. The redundant standalone power/mute toggles added in HA 0.3.1 are removed on the next integration setup; all other entities and local EQ presets remain. On Aura A30 V49, select **Custom EQ** to enable the simple bass/mid/treble groups, ten EQ bands and Flat EQ. Three local Home Assistant preset slots capture only a verified mode or Custom EQ 08 curve; they never save volume, source or other scalar controls. Recall verifies the mode/curve and checks unrelated settings. The Wait time selector is available only on the exact Aura A30 V49 profile; screen shutdown remains a raw code until its labels are verified. These new HA controls are candidate-tested; physical control parity is pending.

Always use one controller per soundbar. The guided wizard reads and observes unknown models; it never guesses SET commands or sends diagnostic data automatically.

[Installation guide](https://smarthomewithme.com/ultimea-soundbars-home-assistant/) (publishing pending physical validation).
The [browser installer](https://smarthomewithme.github.io/shwm-ultimea/) is served from GitHub Pages. It uses the separate [local provisioning firmware](esphome/browser-install.yaml), with USB-only Wi-Fi setup and unique native HA encryption keys. Public firmware is available through the installer; physical validation of this installation path is pending. Do not flash a working production proxy or receiver.

For the HA integration, [open SHWM ULTIMEA in Home Assistant Marketplace](https://my.home-assistant.io/redirect/marketplace_repository/?owner=smarthomewithme&repository=shwm-ultimea&category=integration). When prompted, connect GitHub, add the custom integration repository and choose Install. Restart HA if requested; then follow the setup wizard. Manual installation remains available.

## Source and notices

The code, registry and public regression fixtures here are a curated distribution of the SHWM project. Raw device reports, private installer credentials, managed tokens and historical development records are not included. Applicable MIT notices and source provenance are retained in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Copyright in SHWM's original contributions remains with their authors; third-party covered material retains its applicable license.
