# Something does not work

## Resetting WiFi and password

Any of these removes the WiFi settings and the password of the web interface and opens the [hotspot](network.md#hotspot). HomeKit pairing, other settings and the password of the hotspot are kept.

- Hold the button on the device for 10 seconds, if it has one, or
- within 30 seconds after power on, change the state of the input (switch) 10 times, or
- disconnect the device from power 6 times in a row, each time less than 10 seconds after power on.

**Warning:** the button and the terminals of devices without a housing of their own can carry mains voltage. Use the switch or the fuse instead.

## Deleting everything without the web interface

For devices with a button: disconnect the device from power and connect it again. While the LED blinks, in the first 3 seconds, press the button and hold it for 2 seconds. All settings are deleted, also WiFi and HomeKit pairing. The device starts in **failsafe mode**: only the web interface in the hotspot works, so other firmware can be installed even if this one crashes. Restart it to use it normally.

## No connection to the WiFi

- 2.4 GHz only. If your router uses one name for both bands, that is fine.
- WPA3 only is not supported by all models, use "WPA2/WPA3".
- Name and password are case sensitive.
- If the WiFi was replaced: [reset the WiFi settings](#resetting-wifi-and-password), then connect to the hotspot.

## The Home app does not find the device

- Is it already paired? See "Settings" → "HomeKit". If it is, but is not in your home, use "Remove pairing".
- Phone and device have to be in the same network, not in a guest network or another VLAN. The device is found by mDNS (Bonjour), some routers have a setting that blocks it: "client isolation", "multicast filter" or "IGMP snooping".
- Restart device and router, then try the code from "Show setup code" again.

## "No Response" in the Home app

- Does the web interface open? If not, it is the WiFi. Check the signal under "Settings" → "Network".
- Has the device restarted? See "Settings" → "System" → "Device".
- Are all connections used? See "Settings" → "HomeKit" and [Connections](homekit.md#connections).
- If only this happens away from home, it is the home hub.

## The web interface refuses the password

"Too many attempts": wait until the time shown is over, see [Lock after wrong passwords](security.md#lock-after-wrong-passwords). If a script or home automation server uses an old password, its computer is locked again and again, but not others.

## The device gets hot

It turns off all outputs if it gets too hot. Check the load and that there is enough space around it.

## Reporting a problem

[Issues](https://github.com/vistalba/shelly-homekit/issues) of this project, with model, version, [log](log.md) and, if there is one, the crash report.
