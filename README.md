[![License](https://img.shields.io/badge/License-Apache%202.0-blue.svg)](https://opensource.org/licenses/Apache-2.0)
[![Gitter](https://badges.gitter.im/shelly-homekit/community.svg)](https://gitter.im/shelly-homekit/community?utm_source=badge&utm_medium=badge&utm_campaign=pr-badge)

# Open Source Apple HomeKit Firmware for Shelly Devices

This firmware exposes Shelly devices as Apple HomeKit accessories.

It replaces stock firmware, [installation](#installation) is done in the web interface of the device. Going
[back to stock firmware](#back-to-stock-firmware) is possible too.

This is a maintained fork of [mongoose-os-apps/shelly-homekit](https://github.com/mongoose-os-apps/shelly-homekit).

## Supported devices

| Device | Switch<sup>1</sup> | Input as button or sensor<sup>2</sup> | Garage door | Roller shutter | Light | Power measurement | Temperature, humidity<sup>3</sup> | File |
|:--|:-:|:-:|:-:|:-:|:-:|:-:|:-:|:--|
| **Gen 1** | | | | | | | | |
| [Shelly 1](https://kb.shelly.cloud/knowledge-base/shelly-1) ★ | ✓ | ✓ | ✓ |  |  |  | ✓ | `Shelly1` |
| [Shelly 1L](https://kb.shelly.cloud/knowledge-base/shelly-1l) | ✓ | ✓ |  |  |  | – |  | `Shelly1L` |
| [Shelly 1PM](https://kb.shelly.cloud/knowledge-base/shelly-1pm) | ✓ | ✓ | ✓ |  |  | ✓ | ✓ | `Shelly1PM` |
| Shelly 2 | ✓ | ✓ | ✓ |  |  |  |  | `Shelly2` |
| [Shelly 2.5](https://kb.shelly.cloud/knowledge-base/shelly-2-5) ★ | ✓ | ✓ | ✓ | ✓ |  | ✓ |  | `Shelly25` |
| [Shelly i3](https://kb.shelly.cloud/knowledge-base/shelly-i3) |  | ✓ |  |  |  |  |  | `ShellyI3` |
| [Shelly Plug](https://kb.shelly.cloud/knowledge-base/shelly-plug) | ✓ |  |  |  |  | ✓ |  | `ShellyPlug` |
| [Shelly Plug S](https://kb.shelly.cloud/knowledge-base/shelly-plug-s) | ✓ |  |  |  |  | ✓ |  | `ShellyPlugS` |
| [Shelly Uni](https://kb.shelly.cloud/knowledge-base/shelly-uni) | ✓ | ✓ | ✓ |  |  |  | ✓ | `ShellyUNI` |
| [Shelly Duo](https://kb.shelly.cloud/knowledge-base/shelly-duo-duo-gu10) |  |  |  |  | CCT | – |  | `ShellyDuo` |
| [Shelly Duo RGBW](https://kb.shelly.cloud/knowledge-base/shelly-bulb-duo-rgbw) |  |  |  |  | RGBW | – |  | `ShellyColorBulb` |
| [Shelly Vintage](https://kb.shelly.cloud/knowledge-base/shelly-vintage) |  |  |  |  | dimmable | – |  | `ShellyVintage` |
| [Shelly RGBW2](https://kb.shelly.cloud/knowledge-base/shelly-rgbw2) |  |  |  |  | RGBW, CCT | – |  | `ShellyRGBW2` |
| **Plus (Gen 2)** | | | | | | | | |
| [Shelly Plus 1](https://kb.shelly.cloud/knowledge-base/shelly-plus-1) ★ | ✓ | ✓ | ✓ |  |  |  | ✓ | `ShellyPlus1` |
| [Shelly Plus 1 Mini](https://kb.shelly.cloud/knowledge-base/shelly-plus-1-mini) | ✓ | ✓ | ✓ |  |  |  |  | `ShellyPlus1Mini` |
| [Shelly Plus 1PM](https://kb.shelly.cloud/knowledge-base/shelly-plus-1pm) | ✓ | ✓ | ✓ |  |  | ✓ | ✓ | `ShellyPlus1PM` |
| [Shelly Plus 1PM Mini](https://kb.shelly.cloud/knowledge-base/shelly-plus-1pm-mini) | ✓ | ✓ | ✓ |  |  | ✓ |  | `ShellyPlus1PMMini` |
| [Shelly Plus 2PM](https://kb.shelly.cloud/knowledge-base/shelly-plus-2pm) ★ | ✓ | ✓ | ✓ | ✓ |  | ✓ | ✓ | `ShellyPlus2PM` |
| [Shelly Plus i4, i4 DC](https://kb.shelly.cloud/knowledge-base/shelly-plus-i4) |  | ✓ |  |  |  |  | ✓ | `ShellyPlusI4` |
| [Shelly Plus Plug S](https://kb.shelly.cloud/knowledge-base/shelly-plus-plug-s) | ✓ |  |  |  |  | ✓ |  | `ShellyPlusPlugS` |
| [Shelly Plus Uni](https://kb.shelly.cloud/knowledge-base/shelly-plus-uni) | ✓ | ✓ | ✓ |  |  |  | ✓ | `ShellyPlusUni` |
| [Shelly Plus RGBW PM](https://kb.shelly.cloud/knowledge-base/shelly-plus-rgbw-pm) | ✓ |  |  |  | RGBW, CCT | – |  | `ShellyPlusRGBWPM` |
| **Gen 3** | | | | | | | | |
| [Shelly 1 Gen3](https://kb.shelly.cloud/knowledge-base/shelly-1-gen3) | ✓ | ✓ | ✓ |  |  |  | ✓ | `Shelly1Gen3` |
| [Shelly 1 Mini Gen3](https://kb.shelly.cloud/knowledge-base/shelly-1-mini-gen3) | ✓ | ✓ | ✓ |  |  |  |  | `ShellyMini1Gen3` |
| [Shelly 1PM Gen3](https://kb.shelly.cloud/knowledge-base/shelly-1pm-gen3) | ✓ | ✓ | ✓ |  |  | ✓ | ✓ | `Shelly1PMGen3` |
| [Shelly 1PM Mini Gen3](https://kb.shelly.cloud/knowledge-base/shelly-1pm-mini-gen3) | ✓ | ✓ | ✓ |  |  | ✓ |  | `ShellyMini1PMGen3` |
| [Shelly 2PM Gen3](https://kb.shelly.cloud/knowledge-base/shelly-2pm-gen3) | ✓ | ✓ | ✓ | ✓ |  | ✓ | ✓ | `Shelly2PMGen3` |
| [Shelly i4 Gen3](https://kb.shelly.cloud/knowledge-base/shelly-i4-gen3) |  | ✓ |  |  |  |  | ✓ | `ShellyI4Gen3` |
| [Shelly Plug S Gen3](https://www.shelly.com/products/shelly-plug-s-gen3) | ✓ |  |  |  |  | ✓ |  | `ShellyPlugSGen3` |

✓ supported, – possible but not supported yet, empty: not available. Pro devices are not supported.

★ In use on real devices. **All others have not been tried on real devices yet.** They are built from the same source and
partly tested in emulators: network, HomeKit, updates and automatic revert on all Plus and Gen 3 models, lights on a
simulated RGBW2. What is not emulated: WiFi, relays, inputs and power measurement. Try one that is easy to reach first, and
please report how it went.

<sup>1</sup> Or lock, outlet, valve.  
<sup>2</sup> Stateless switch, doorbell, or sensor: motion, occupancy, contact, smoke, leak, carbon monoxide, carbon dioxide.  
<sup>3</sup> With DS18B20 sensors (up to 5 on Plus and Gen 3, up to 3 on Gen 1) or one DHT sensor. Needs the Sensor AddOn or
the [Plus AddOn](https://kb.shelly.cloud/knowledge-base/shelly-plus-add-on), except on Uni and Plus Uni.

### What can it be used for?

| Use | Devices | Options |
|:--|:--|:--|
| Switch, lock, outlet, valve | All with an output | [Input modes](docs/input-modes.md) for push buttons, toggle switches, motion sensors and timers; auto off |
| Doorbell, buttons, sensors | All with an input | Doorbell can be [combined with a lock](docs/input-modes.md) |
| [Garage door](docs/garage-door.md) | 1, 1PM, 2, 2.5, 2PM, Uni | One or two contacts; separate outputs to open and close on 2.5 and 2PM; openers that stop while moving |
| [Roller shutter, venetian blinds](docs/roller-shutter.md) | 2.5, 2PM | Slats (tilt), manual calibration |
| Light | Duo, Vintage, RGBW | Brightness, color temperature, color |

1, 1PM and 2PM are the models of all generations, including Mini.

Not supported yet:
 * Cloud connections: no Shelly Cloud, no MQTT
 * Remote actions (web hooks)
 * Valve with timer support

## Quick Start

### Installation

Firmware is in [releases](https://github.com/vistalba/shelly-homekit/releases), see [vendor/README.md](vendor/README.md) for what it is made of.

The file for a device is `shelly-homekit-<File>.zip`, with the name from the [table above](#supported-devices), e.g.
`shelly-homekit-Shelly1.zip`.

Everything is done in the web interface of the device.

#### From an earlier version of Shelly-HomeKit

Open the web interface, choose the file for your device in "Firmware" and upload it. Settings and HomeKit pairing are
kept. From then on the device finds new versions by itself.

#### From stock firmware

**Important:** first update to the latest stock firmware.

* Plus and Gen 3: "Settings" → "Firmware" → "Custom upload" (name depends on the version), choose the file.
* First generation: stock firmware does not accept files, only an address, and only one without
  encryption, so not one on GitHub. Serve the file from a computer in the same network:
  1. In the directory with the file, run `python3 -m http.server 8080`.
  2. Open this address in the browser, with the address of the device instead of `A.B.C.D` and the address of the
     computer instead of `E.F.G.H`, for Shelly 1:
     `http://A.B.C.D/ota?url=http://E.F.G.H:8080/shelly-homekit-Shelly1.zip`

#### Back to stock firmware

Use "Revert to Stock" in the web interface: "From Shelly" installs the latest version, "From mirror" a copy that can be
older. If the latest one is rejected as "too big" on a Gen 3 device, use the one from the mirror.

### Access to the web interface

Set a password in the web interface, without it anyone in your network can control the device.

Requests from other web sites that you have open in the browser are rejected, except for basic information (`Shelly.GetInfo`: name, model, version), which tools use to find devices. Without a password the device can only be accessed by its IP address, a name without dots or a name in a local domain (`.local`, `.lan`, `.home`, `.home.arpa`, `.internal`, `.intra`, `.corp`, `.localdomain`, `.private`, `.fritz.box`). To allow other names of the device, e.g. those of a reverse proxy, or a dashboard on another web site, add them to "Allowed Hosts" in the security settings or use RPC:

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
