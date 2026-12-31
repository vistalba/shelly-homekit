# Network

"Settings" → "Network".

## WiFi

![WiFi](images/wifi.png)

2.4 GHz only. A **second network** is used if the first one is not available. If the device cannot connect with new settings, see [Something does not work](troubleshooting.md#no-connection-to-the-wifi).

Signal: more than -65 dBm is good, less than -80 dBm causes problems.

A fixed address (under "Advanced") is only needed if your router cannot reserve one for the device.

## Hotspot

![Hotspot](images/hotspot.png)

As long as WiFi is not configured, the device opens a hotspot with the name of the device, e.g. `shelly1-A1B2C3`. If you rename the device, the hotspot gets that name too, unless you have given it another one under "Advanced". The password is `shelly-homekit`, the address is http://192.168.33.1. It turns off 15 minutes after power on or the last use.

Everyone can read this password here, so set your own one. The password that you choose during the first setup is used for the hotspot too.

Once the device is connected to your WiFi the hotspot is off, also after a power cut and if the WiFi is not available. [Resetting the WiFi settings](troubleshooting.md#resetting-wifi-and-password) turns it on again.

## Time

![Time](images/time.png)

The device needs the time only for the log and the crash report, everything else works without it.

**Time server** is empty by default: the device uses the one that your router announces (DHCP), otherwise `time.google.com`. If you enter one, only that is used, e.g. the address of your router if the device has no access to the internet.
