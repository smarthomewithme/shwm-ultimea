"""Local USB setup, independent of hosted enrollment or managed updates."""
import esphome.codegen as cg
import esphome.config_validation as cv
from esphome.components import esp32_ble_tracker, uart, wifi
from esphome.components.shwm_ultimea import Ultimea

DEPENDENCIES = ["api", "wifi", "esp32_ble_tracker", "uart", "shwm_ultimea"]
ns = cg.esphome_ns.namespace("shwm_ultimea_local")
Provisioner = ns.class_("Provisioner", cg.Component, uart.UARTDevice)
CONFIG_SCHEMA = cv.Schema({
    cv.GenerateID(): cv.declare_id(Provisioner),
    cv.Required("control_id"): cv.use_id(Ultimea),
    cv.Required("tracker_id"): cv.use_id(esp32_ble_tracker.ESP32BLETracker),
    cv.Required("release_version"): cv.string,
}).extend(uart.UART_DEVICE_SCHEMA).extend(cv.COMPONENT_SCHEMA)

async def to_code(config):
    wifi.request_wifi_scan_results_listener()
    var = cg.new_Pvariable(config["id"])
    await cg.register_component(var, config)
    await uart.register_uart_device(var, config)
    cg.add(var.set_control(await cg.get_variable(config["control_id"])))
    cg.add(var.set_tracker(await cg.get_variable(config["tracker_id"])))
    cg.add(var.set_version(config["release_version"]))
