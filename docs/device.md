# Device

"Settings" → "System" → "Device".

![Device](images/device.png)

## Reason of the last start

| | |
|:--|:--|
| Power on | Normal |
| Reset signal | Normal, e.g. after the first installation |
| Restart | Normal: by the web interface, an update or changed settings |
| Crash | Error in the firmware |
| Did not react any more | The device was stuck and has restarted itself |
| Supply voltage too low | Bad contact, or the device is defective |

**Unexpected restarts** counts the last three rows since the installation of 2.20.0. One within months is no reason to worry. If the number grows, please [report it](https://github.com/vistalba/shelly-homekit/issues) with the [crash report](log.md#crash-report).

## Factory settings

"Reset" deletes everything: WiFi, password, names, HomeKit pairing. If you only want to change the WiFi, see [Resetting WiFi and password](troubleshooting.md#resetting-wifi-and-password).

## LED

| LED | Meaning |
|:--|:--|
| Off | Everything is fine |
| Mostly on, flickers | Hotspot is on, waiting for WiFi settings |
| Blinks fast, evenly | Connects to WiFi, or installs an update |
| Blinks once a second, evenly | Not in the Home app yet |
| Flashes shortly once a second | HomeKit is not running |
| Blinks very fast for a moment | "Identify" in the Home app |

Shelly Plug S: its LED is only used if "LED shows state" is on.

## Flash memory

Flash memory wears out if it is written too often, so the device writes only if something has changed:

- settings, when you save them
- state of switches and lights, at most every 8 seconds, and the position of covers after each movement
- a counter when it starts and 10 seconds later, see [Resetting WiFi and password](troubleshooting.md#resetting-wifi-and-password)
- the crash report after a crash

Status, consumption, the log and the automatic changes of adaptive lighting are not written.
