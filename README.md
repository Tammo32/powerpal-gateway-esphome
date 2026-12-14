# Powerpal gateway (ESPHome)

An [ESPHome](https://esphome.io/) config and external component that turns a plain ESP32 board into a Bluetooth gateway for a **Powerpal** energy monitor. The ESP32 connects to the Powerpal over Bluetooth LE and sends live power, daily energy, total energy and battery level to Home Assistant, with no cloud in between.

It builds and runs on **ESPHome 2026.11** with stock ESPHome components plus the `powerpal_ble` component in `components/`.

This project is not affiliated with Powerpal.

## What you get in Home Assistant

| Entity | Notes |
|---|---|
| **Powerpal Power** | Watts, averaged over the last 5 one-minute readings |
| **Powerpal Daily Energy** | kWh since midnight; resets on the first reading of a new day |
| **Powerpal Total Energy** | kWh, ever-increasing; use this one in the Energy dashboard as grid consumption |
| **Powerpal Battery** | % |
| **Powerpal BLE Connection** | A switch to drop or re-open the Bluetooth link (handy when you want to use the Powerpal app) |
| WiFi Signal, Uptime, IP Address, Connected SSID, Mac Address, ESPHome Version, Restart | The usual housekeeping |

## The hard-won bits

- **The Powerpal only talks to one device at a time.** If your phone has ever paired with it, the phone will quietly grab the connection whenever its Bluetooth is on, even with syncing turned off in the Powerpal app. The gateway then shows as connected but no readings arrive. Turning Bluetooth off on the phone (or keeping it out of range) is what fixed it. To use the app again: turn off the **Powerpal BLE Connection** switch (or unplug the ESP32), turn on the phone's Bluetooth, sync, then turn Bluetooth off and the switch back on.
- **Older Powerpal components don't build on ESPHome 2026.x.** The original component shipped inside a fork of ESPHome with its own `ble_client`, and on 2026.x that fails with a `gattc_event_handler` "conflicting return type" error. The component here is standalone and uses ESPHome's own `ble_client`, so no downgrade is needed.
- **Totals survive a reboot.** Total and daily energy are saved to flash every 10 readings and on every Bluetooth disconnect, then restored at boot, so a restart or OTA update doesn't send the Energy dashboard back to 0.
- **Bluetooth characteristic handles are looked up at connect time** rather than hard-coded.
- **`pulses_per_kwh` must match your meter.** It's printed on the meter as imp/kWh (1000 on most). The wrong value scales every reading.
- **Changing IP addresses:** the `api:` block has `outgoing_connection:` (ESPHome 2026.10 or later, Home Assistant 2026.10 or later), so the gateway dials Home Assistant itself and stays connected when its DHCP address changes. It needs API encryption, and the device must already be added in Home Assistant.
- **The logs show your Powerpal's device ID and cloud API key** at INFO level after each connection. Don't paste unedited logs anywhere public.
- **No cloud upload.** While the gateway holds the connection, the Powerpal app and cloud get nothing. Open the app now and then (see the first point) if you want its history to stay current.

## Setup

1. **Hardware:** any classic ESP32 dev board (`esp32dev`) within Bluetooth range of the Powerpal, on 2.4 GHz Wi-Fi.
2. **Find your Powerpal's details:**
   - **Bluetooth MAC address:** scan with a BLE scanner app such as nRF Connect and look for the device named Powerpal. Do this with the Powerpal app closed.
   - **Pairing code:** the 6-digit code shown in the Powerpal app.
3. In ESPHome Device Builder, copy in `powerpal-gateway.yaml` and the `components/` folder next to it, so the path is `components/powerpal_ble/`.
4. Add the secrets from `secrets.example.yaml` to your ESPHome `secrets.yaml`.
5. At the top of `powerpal-gateway.yaml`, set the three `substitutions:` to your MAC address, pairing code and meter pulse rate.
6. Install it, then adopt the device in Home Assistant.
7. Watch the logs for `Authentication successful` and `Subscribed to measurement notifications`. Readings arrive once a minute.
8. In Home Assistant's Energy dashboard, add **Powerpal Total Energy** as grid consumption.

## Credits

- The Powerpal Bluetooth protocol work and the original `powerpal_ble` component are by [WeekendWarrior1](https://github.com/WeekendWarrior1/powerpal_ble).
- This version started from muneeb1990's fork of that component and was reworked for ESPHome 2026.x, with flash persistence and dynamic characteristic discovery.
- The Home Assistant community thread [Powerpal smart energy monitor](https://community.home-assistant.io/t/powerpal-smart-energy-monitor/263713) is where most of this was worked out.

## License

[GPL-3.0](LICENSE), the same as the component it's based on.
