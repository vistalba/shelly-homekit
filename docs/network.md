# Network

"Settings" → "Network".

## WiFi status

![WiFi status](images/wifi.png)

What the device is using at the moment: network, encryption, signal, address, gateway, DNS and time server. Netmask, access point, channel and MAC address are under "Advanced".

Signal: more than -65 dBm is good, less than -80 dBm causes problems. With several access points see [Roaming](#roaming).

**Encryption** is what the access point offers. Shelly 1, 2.5 and other devices of the first generation only support up to WPA2, so they use WPA2 if it says "WPA/WPA2".

## Network 1 and 2

![Network 1](images/network.png)

2.4 GHz only. **Network 2** is used if network 1 is not available. Each has its own settings. If the device cannot connect with new settings, see [Something does not work](troubleshooting.md#no-connection-to-the-wifi).

A **fixed IP address** (under "Advanced") is only needed if your router cannot reserve one for the device.

**DNS server** and **time server** can be set with and without a fixed address. If you enter one, only that is used. If they are empty:

| Fixed IP address | DNS server | Time server |
|---|---|---|
| Off | the one from the router (DHCP), otherwise `9.9.9.9` | the one from the router, otherwise `pool.ntp.org` |
| On | `9.9.9.9` | `pool.ntp.org` |

The time is only needed for the log and the crash report, DNS only for the time server and for [going back to the stock firmware](firmware.md). HomeKit works without both.

## Roaming

![Roaming](images/roaming.png)

Only matters if you have more than one access point with the same network name. The device moves to another one

- if it loses the connection, e.g. because the access point restarts: at once
- if the signal is weaker than the level you choose: it looks every 10 minutes, the other one has to be at least 5 dB better
- **back to the best one**: 5, 15 and 45 minutes after a loss or a power cut, then every 6 hours, if the other one is at least 10 dB better
- from network 2 back to network 1: it looks every 10 minutes, the signal has to be better than the level you choose

A change interrupts the connection for a few seconds, relays do not switch.

**802.11k, v and r** (under "Advanced") let the access point help. Only Plus, Mini and Gen3 devices support them, the access point has to as well. They are off by default. Try them on one device first.

| | What it does |
|---|---|
| 802.11k | The device tells the access point which others it can receive |
| 802.11v | The access point can ask the device to change to a better one |
| 802.11r | That change is faster. Useless without 802.11v. Some access points have problems with it, turn it off if the device does not connect |

## Hotspot

![Hotspot](images/hotspot.png)

As long as WiFi is not configured, the device opens a hotspot with the name of the device, e.g. `shelly1-A1B2C3`. If you rename the device, the hotspot gets that name too. The password is `shelly-homekit`, the address is http://192.168.33.1. It turns off 15 minutes after power on or the last use.

Everyone can read this password here, so set your own one. The password that you choose during the first setup is used for the hotspot too.

Once the device is connected to your WiFi the hotspot is off, also after a power cut and if the WiFi is not available. [Resetting the WiFi settings](troubleshooting.md#resetting-wifi-and-password) turns it on again.
