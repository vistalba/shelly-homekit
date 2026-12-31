# Network

"Settings" → "Network".

## WiFi status

![WiFi status](images/wifi.png)

What the device is using at the moment: network, encryption, signal, address, gateway, DNS and time server. Netmask, access point, channel and MAC address are under "Advanced".

Signal: more than -65 dBm is good, less than -80 dBm causes problems. In that case the device looks for a better access point of the same network every 10 minutes.

**Encryption** is what the access point offers. Shelly 1, 2.5 and other devices of the first generation only support up to WPA2, so they use WPA2 if it says "WPA/WPA2".

## Network 1 and 2

![Network 1](images/network.png)

2.4 GHz only. **Network 2** is used if network 1 is not available. Each has its own settings. If the device cannot connect with new settings, see [Something does not work](troubleshooting.md#no-connection-to-the-wifi).

A **fixed IP address** (under "Advanced") is only needed if your router cannot reserve one for the device.

**DNS server** and **time server** can be set with and without a fixed address. If they are empty:

| Fixed IP address | DNS server | Time server |
|---|---|---|
| Off | the one from the router (DHCP) | the one from the router, `time.google.com` if it does not announce any |
| On | none | `time.google.com`, only works if there is a DNS server |

- If you enter a time server, only that is used. Without a DNS server it has to be an IP address.
- The time is only needed for the log and the crash report, DNS only for the time server and for [going back to the stock firmware](firmware.md). HomeKit works without both.

## Hotspot

![Hotspot](images/hotspot.png)

As long as WiFi is not configured, the device opens a hotspot with the name of the device, e.g. `shelly1-A1B2C3`. If you rename the device, the hotspot gets that name too. The password is `shelly-homekit`, the address is http://192.168.33.1. It turns off 15 minutes after power on or the last use.

Everyone can read this password here, so set your own one. The password that you choose during the first setup is used for the hotspot too.

Once the device is connected to your WiFi the hotspot is off, also after a power cut and if the WiFi is not available. [Resetting the WiFi settings](troubleshooting.md#resetting-wifi-and-password) turns it on again.
