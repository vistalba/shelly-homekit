[![License](https://img.shields.io/badge/License-Apache%202.0-blue.svg)](https://opensource.org/licenses/Apache-2.0)
[![Gitter](https://badges.gitter.im/shelly-homekit/community.svg)](https://gitter.im/shelly-homekit/community?utm_source=badge&utm_medium=badge&utm_campaign=pr-badge)

# Open Source Apple HomeKit Firmware for Shelly Devices

This firmware exposes Shelly devices as Apple HomeKit accessories.

It replaces stock firmware, [installation](#installation) is done in the web interface of the device. Going
[back to stock firmware](#back-to-stock-firmware) is possible too.

This is a maintained fork of [mongoose-os-apps/shelly-homekit](https://github.com/mongoose-os-apps/shelly-homekit).

## Supported devices

| Device | Switch<sup>1</sup> | Input<sup>2</sup> | Garage | Shutter | Power | Temp.<sup>3</sup> | File |
| :-- | :-: | :-: | :-: | :-: | :-: | :-: | :-- |
| **Gen 1** |  |  |  |  |  |  |  |
| [1](https://kb.shelly.cloud/knowledge-base/shelly-1) ★ | ✓ | ✓ | ✓ |  |  | ✓ | `1` |
| [1L](https://kb.shelly.cloud/knowledge-base/shelly-1l) | ✓ | ✓ |  |  | – |  | `1L` |
| [1PM](https://kb.shelly.cloud/knowledge-base/shelly-1pm) | ✓ | ✓ | ✓ |  | ✓ | ✓ | `1PM` |
| 2 | ✓ | ✓ | ✓ |  |  |  | `2` |
| [2.5](https://kb.shelly.cloud/knowledge-base/shelly-2-5) ★ | ✓ | ✓ | ✓ | ✓ | ✓ |  | `25` |
| [i3](https://kb.shelly.cloud/knowledge-base/shelly-i3) |  | ✓ |  |  |  |  | `I3` |
| [Plug](https://kb.shelly.cloud/knowledge-base/shelly-plug) | ✓ |  |  |  | ✓ |  | `Plug` |
| [Plug S](https://kb.shelly.cloud/knowledge-base/shelly-plug-s) | ✓ |  |  |  | ✓ |  | `PlugS` |
| [Uni](https://kb.shelly.cloud/knowledge-base/shelly-uni) | ✓ | ✓ | ✓ |  |  | ✓ | `UNI` |
| **Plus (Gen 2)** |  |  |  |  |  |  |  |
| [Plus 1](https://kb.shelly.cloud/knowledge-base/shelly-plus-1) ★ | ✓ | ✓ | ✓ |  |  | ✓ | `Plus1` |
| [Plus 1 Mini](https://kb.shelly.cloud/knowledge-base/shelly-plus-1-mini) | ✓ | ✓ | ✓ |  |  |  | `Plus1Mini` |
| [Plus 1PM](https://kb.shelly.cloud/knowledge-base/shelly-plus-1pm) | ✓ | ✓ | ✓ |  | ✓ | ✓ | `Plus1PM` |
| [Plus 1PM Mini](https://kb.shelly.cloud/knowledge-base/shelly-plus-1pm-mini) | ✓ | ✓ | ✓ |  | ✓ |  | `Plus1PMMini` |
| [Plus 2PM](https://kb.shelly.cloud/knowledge-base/shelly-plus-2pm) ★ | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | `Plus2PM` |
| [Plus i4, i4 DC](https://kb.shelly.cloud/knowledge-base/shelly-plus-i4) |  | ✓ |  |  |  | ✓ | `PlusI4` |
| [Plus Plug S](https://kb.shelly.cloud/knowledge-base/shelly-plus-plug-s) | ✓ |  |  |  | ✓ |  | `PlusPlugS` |
| [Plus Uni](https://kb.shelly.cloud/knowledge-base/shelly-plus-uni) | ✓ | ✓ | ✓ |  |  | ✓ | `PlusUni` |
| **Gen 3** |  |  |  |  |  |  |  |
| [1 Gen3](https://kb.shelly.cloud/knowledge-base/shelly-1-gen3) | ✓ | ✓ | ✓ |  |  | ✓ | `1Gen3` |
| [1 Mini Gen3](https://kb.shelly.cloud/knowledge-base/shelly-1-mini-gen3) | ✓ | ✓ | ✓ |  |  |  | `Mini1Gen3` |
| [1PM Gen3](https://kb.shelly.cloud/knowledge-base/shelly-1pm-gen3) | ✓ | ✓ | ✓ |  | ✓ | ✓ | `1PMGen3` |
| [1PM Mini Gen3](https://kb.shelly.cloud/knowledge-base/shelly-1pm-mini-gen3) | ✓ | ✓ | ✓ |  | ✓ |  | `Mini1PMGen3` |
| [2PM Gen3](https://kb.shelly.cloud/knowledge-base/shelly-2pm-gen3) | ✓ | ✓ | ✓ | ✓ | ✓ | ✓ | `2PMGen3` |
| [i4 Gen3](https://kb.shelly.cloud/knowledge-base/shelly-i4-gen3) |  | ✓ |  |  |  | ✓ | `I4Gen3` |
| [Plug S Gen3](https://www.shelly.com/products/shelly-plug-s-gen3) | ✓ |  |  |  | ✓ |  | `PlugSGen3` |

Lights:

| Device | Brightness | White tones (CCT) | Color | Switch<sup>1</sup> | Power | File |
|:--|:-:|:-:|:-:|:-:|:-:|:--|
| [Duo](https://kb.shelly.cloud/knowledge-base/shelly-duo-duo-gu10) | ✓ | ✓ |  |  | – | `Duo` |
| [Duo RGBW](https://kb.shelly.cloud/knowledge-base/shelly-bulb-duo-rgbw) | ✓ |  | ✓ |  | – | `ColorBulb` |
| [Vintage](https://kb.shelly.cloud/knowledge-base/shelly-vintage) | ✓ |  |  |  | – | `Vintage` |
| [RGBW2](https://kb.shelly.cloud/knowledge-base/shelly-rgbw2) | ✓ | ✓ | ✓ |  | – | `RGBW2` |
| [Plus RGBW PM](https://kb.shelly.cloud/knowledge-base/shelly-plus-rgbw-pm) | ✓ | ✓ | ✓ | ✓ | – | `PlusRGBWPM` |

✓ supported, – possible but not supported yet, empty: not available. Power is power measurement, Shutter roller shutters, File the last part of the
[file name](#installation). Pro devices are not supported.

★ In use on real devices. **All others have not been tried on real devices yet.** They are built from the same source and
partly tested in emulators: network, HomeKit, updates and automatic revert on all Plus and Gen 3 models, lights on a
simulated RGBW2. What is not emulated: WiFi, relays, inputs and power measurement. Try one that is easy to reach first, and
please report how it went.

<sup>1</sup> Or lock, outlet, valve.  
<sup>2</sup> As an accessory of its own: stateless switch, doorbell, or sensor: motion, occupancy, contact, smoke, leak, carbon monoxide, carbon dioxide.  
<sup>3</sup> Temperature and humidity, with DS18B20 sensors (up to 5 on Plus and Gen 3, up to 3 on Gen 1) or one DHT sensor. Needs the Sensor AddOn or
the [Plus AddOn](https://kb.shelly.cloud/knowledge-base/shelly-plus-add-on), except on Uni and Plus Uni.

### What can it be used for?

| Use | Devices | Options |
|:--|:--|:--|
| Switch, lock, outlet, valve | All with an output | [Input modes](docs/input-modes.md) for push buttons, toggle switches, motion sensors and timers; auto off |
| Doorbell, buttons, sensors | All with an input | Doorbell can be [combined with a lock](docs/input-modes.md) |
| [Garage door](docs/garage-door.md) | 1, 1PM, 2, 2.5, 2PM, Uni | One or two contacts; separate outputs to open and close on 2.5 and 2PM; openers that stop while moving |
| [Roller shutter, venetian blinds](docs/roller-shutter.md) | 2.5, 2PM | Automatic or manual calibration, slats (tilt) |
| Light | Duo, Vintage, RGBW | Brightness, color temperature, color |

1, 1PM and 2PM are the models of all generations, including Mini.

Not supported yet:
 * Cloud connections: no Shelly Cloud, no MQTT
 * Remote actions (web hooks)
 * Valve with timer support

## Quick Start

### Installation

Firmware is in [releases](https://github.com/vistalba/shelly-homekit/releases), see [vendor/README.md](vendor/README.md) for what it is made of.

The file for a device is `shelly-homekit-Shelly<File>.zip`, with "File" from the [table above](#supported-devices).
Example: `Plus2PM` is `shelly-homekit-ShellyPlus2PM.zip`.

Everything is done in the web interface of the device.

#### From an earlier version of Shelly-HomeKit

Open the web interface and choose the file for your device: "Settings" → "System" → "Firmware" → "Advanced" →
"Install a file" (before 2.19.0: "Firmware" → "Upload"). Settings and HomeKit pairing are kept. From then on the device
finds new versions by itself.

`http://A.B.C.D/ota?url=<address of the file>` does the same with a file from a web server. Your browser downloads it,
so the server has to allow that ([CORS](https://developer.mozilla.org/docs/Web/HTTP/Guides/CORS)). You have to log in
if there is a password, and to confirm the address because other web sites can link to this page too.

#### From stock firmware

**Important:** first update to the latest stock firmware.

* Plus and Gen 3: "Settings" → "Firmware" → "Custom upload" (name depends on the version), choose the file.
* First generation: stock firmware does not accept files, only an address, and only one without
  encryption, so not one on GitHub. Serve the file from a computer in the same network:
  1. In the directory with the file, run `python3 -m http.server 8080`.
  2. Open this address in the browser, with the address of the device instead of `A.B.C.D` and the address of the
     computer instead of `E.F.G.H`, for Shelly 1:
     `http://A.B.C.D/ota?url=http://E.F.G.H:8080/shelly-homekit-Shelly1.zip`

#### Back to the previous version

"Settings" → "System" → "Firmware" → "Previous version" installs the version that the device had before, if there is a
release of it. If the device does not know it, for example after the update to 2.19.0, it is the last release before the
current one. Settings and HomeKit pairing are kept. Other versions can be installed as a file.

#### Back to stock firmware

"Settings" → "System" → "Firmware" → "Advanced" in the web interface: "From Shelly" installs the latest version, "From mirror" a copy that can be
older. If the latest one is rejected as "too big" on a Gen 3 device, use the one from the mirror.

### WiFi setup

A device without WiFi settings opens a hotspot named after its model and ID, e.g. `shelly1-A1B2C3`. The password is
**`shelly-homekit`**, the web interface is at http://192.168.33.1. Everyone can read this password here, please set your own
one: "Settings" → "Network" → "Hotspot". The web interface reminds you until you have done so.

The web interface of a new device asks for your WiFi, a password and a name. The password protects the web interface and
is used for the hotspot from then on.

Once the device is connected to your WiFi, the hotspot is turned off. It stays off after a power outage, and also if the
WiFi is not available. It comes back only if the WiFi settings are reset:

* Hold the button on the device for 10 seconds, if it has one, or
* within 30 seconds after power on, change the state of the input (switch) 10 times, or
* disconnect the device from power 6 times in a row, each time less than 10 seconds after power on.

This also removes the password of the web interface. HomeKit pairing, other settings and the password of the hotspot are
kept.

As long as WiFi is not configured, the hotspot is turned off 15 minutes after power on, or after it was last used.
Disconnect the device from power for a moment to turn it on again. If you want to use it all the time, turn on "Enable
permanently" in the same place.

### Access to the web interface

Set a password in the web interface, without it anyone in your network can control the device.

Requests from other web sites that you have open in the browser are rejected, except for basic information (`Shelly.GetInfo`: name, model, version), which tools use to find devices. Without a password the device can only be accessed by its IP address, a name without dots or a name in a local domain (`.local`, `.lan`, `.home`, `.home.arpa`, `.internal`, `.intra`, `.corp`, `.localdomain`, `.private`, `.fritz.box`). To allow other names of the device, e.g. those of a reverse proxy, or a dashboard on another web site, add them to "Allowed hosts" under "Settings" → "Security" or use RPC:

```
curl http://192.168.1.10/rpc/Shelly.SetConfig -d '{"config": {"allowed_hosts": "dashboard.example.com,*.home.example.com"}}'
```

With a password add `--digest -u admin`. Scripts and home automation servers do not need this. The debug log shows what has been rejected and where it came from.

## Documentation

* This fork: [garage door](docs/garage-door.md), [roller shutter](docs/roller-shutter.md), [input modes](docs/input-modes.md)
* Everything else: [wiki of the original project](https://github.com/mongoose-os-apps/shelly-homekit/wiki). Do not follow its
  instructions for flashing, they install the original firmware.

## Getting Support

Please report bugs and missing features [here](https://github.com/vistalba/shelly-homekit/issues), not to the original
project: the software below has been replaced, problems can be specific to this fork.

Users of the original project can be found in its [Gitter chat room](https://gitter.im/shelly-homekit/community).

## Contributions and Development

Code contributions are welcome, please open a [pull request](https://github.com/vistalba/shelly-homekit/pulls).

The only thing needed to build is Docker: `tools/build.sh Shelly1`. Tests are described in
[build.yaml](.github/workflows/build.yaml).

## Authors

This fork is maintained by [vistalba](https://github.com/vistalba). It is based on the work of the
[authors of the original project](AUTHORS.md).

## License

This firmware is free software and is distributed under [Apache 2.0 license](LICENSE).
