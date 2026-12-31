# Backup

"Settings" → "System" → "Backup".

![Backup](images/backup.png)

**Export** saves the settings to a file, **Import** restores them, on the same device or on another one. What you do not select stays as it is.

| Selection | Contains |
|:--|:--|
| **Devices** (default) | Name, what the device is used as, all settings of its switches, lights, covers, garage door, inputs and sensors, also how they are shown in the Home app |
| **Network** | both networks with fixed IP address, DNS and time server, roaming, if the hotspot is enabled permanently |
| **Allowed hosts** | [Web sites with access to the device](security.md#allowed-hosts) |

## Not in the file

- **Passwords**: enter those of WiFi networks that the device does not know yet when you restore them. The one of the web interface and the hotspot stay as they are on the device.
- **HomeKit pairing**: it belongs to the device. Add another one to the [Home app](homekit.md) as usual, rooms and automations have to be set up again.
- **Calibration of a roller shutter**: motors differ, [calibrate](roller-shutter.md) again. A movement time that you have entered yourself is restored.

The file does contain names of your networks and addresses.

## On another model

This works if it can be used the same way, for example a garage door with two contacts from a Shelly 1 with Sensor AddOn on a Shelly Plus 1 with Plus AddOn. Settings or devices that the other one does not have are listed at the end.

Check the contacts of a garage door and the direction of a roller shutter afterwards, the wiring can be different. Two devices in the same network must not have the same name or fixed IP address.
