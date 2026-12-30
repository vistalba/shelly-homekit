[![License](https://img.shields.io/badge/License-Apache%202.0-blue.svg)](https://opensource.org/licenses/Apache-2.0)
[![Gitter](https://badges.gitter.im/shelly-homekit/community.svg)](https://gitter.im/shelly-homekit/community?utm_source=badge&utm_medium=badge&utm_campaign=pr-badge)

# Open Source Apple HomeKit Firmware for Shelly Devices

This firmware exposes Shelly devices as Apple HomeKit accessories.

Firmware is compatible with stock and can be uploaded via OTA (Watch a 2 minute [video](https://www.youtube.com/watch?v=BZc-kp4dDRw)), for more info take a look at the flashing wiki [here](https://github.com/mongoose-os-apps/shelly-homekit/wiki/Flashing#updating-from-stock-firmware).

Reverting to stock firmware is also possible [see here](https://github.com/mongoose-os-apps/shelly-homekit/wiki/Flashing#reverting-to-stock-firmware).

## Supported devices and features

There is firmware for all devices listed here.

* Shelly 1, 2.5, Plus 1 and Plus 2PM are in use on real devices.
* **All others have not been tried on real devices yet.** They are built from the same source and partly tested in emulators:
  network, HomeKit, updates and automatic revert on all Plus and Gen 3 models, lights on a simulated RGBW2. What is not emulated:
  WiFi, relays, inputs and power measurement. Try one that is easy to reach first, and please report how it went.

### Shelly 1, 2.5, Plus 1 and Plus 2PM

| |[Shelly 1][1]|Shelly 2.5|[Shelly Plus 1][+1]|[Shelly Plus 2PM][+2PM]|
|-|-|-|-|-|
|Switch & Co.<sup>1</sup>|✓|✓|✓|✓|
|[Input modes](docs/input-modes.md), including "Activation Once" and "HomeKit Button"|✓|✓|✓|✓|
|Stateless Input<sup>2</sup>|✓|✓|✓|✓|
|Doorbell combined with a lock|✓|✓|✓|✓|
|Sensors<sup>3</sup>|✓|✓|✓|✓|
|Temperature/Humidity measurement<sup>4</sup>|✓|✗|✓|✓|
|[Garage door opener](docs/garage-door.md)|✓|✓|✓|✓|
|Garage door: second contact|✓<sup>5</sup>|✓|✓<sup>5</sup>|✓|
|Garage door: separate outputs to open and close|✗|✓|✗|✓|
|[Roller shutter mode](docs/roller-shutter.md)|✗|✓|✗|✓|
|Roller shutter: slats (tilt), manual calibration|✗|✓|✗|✓|
|Power measurement|✗|✓|✗|✓|

### Other devices

[Input modes](docs/input-modes.md) and the options of the [garage door opener](docs/garage-door.md) are the same as above, 2PM G3 has slat control and manual
calibration in [roller shutter mode](docs/roller-shutter.md) too.

#### Gen 3

|                                            |[1 G3]   |[1PM G3] |[2PM G3] |[I4 G3]  |[Mini1 G3]|[Mini1PM G3]|[PlugS G3]
|-                                           |-        |-        |-        |-        |-         |-           |-   
|Switch & Co.<sup>1</sup>                    |✓        |✓        |✓        |✗        |✓         |✓           |✓
|Stateless Input<sup>2</sup>                 |✓        |✓        |✓        |✓        |✓         |✓           |✗
|Sensors<sup>3</sup>                         |✓        |✓        |✓        |✓        |✓         |✓           |✗
|Garage door opener                          |✓        |✓        |✓        |✗        |✓         |✓           |✗
|Roller shutter mode                         |✗        |✗        |✓        |✗        |✗         |✗           |✗
|Power measurement                           |✗        |✓        |✓        |✗        |✗         |✓           |✓
|Temperature/Humidity measurement<sup>4</sup>|✓        |✓        |✓        |✓        |✗         |✗           |✗

#### Plus

| |[+1Mini]|[+1PMMini]|[+1PM]|+i4 [AC]/[DC]|[+Plug S]|[+Uni]|
|-|-|-|-|-|-|-|
|Switch & Co.<sup>1</sup>|✓|✓|✓|✗|✓|✓|
|Stateless Input<sup>2</sup>|✓|✓|✓|✓|✗|✓|
|Sensors<sup>3</sup>|✓|✓|✓|✓|✗|✓|
|Garage door opener|✓|✓|✓|✗|✗|✓|
|Roller shutter mode|✗|✗|✗|✗|✗|✗|
|Power measurement|✗|✓|✓|✗|✓|✗|
|Temperature/Humidity measurement<sup>4</sup>|✗|✗|✓|✓|✗|✓|

#### Plus light controllers

|                         |[+RGBWPM]|
|-|-|
|Brightness control       |✓|
|CCT                      |✓|
|RGB(W)                   |✓|
|Switch & Co <sup>1</sup> |✓|
|Power measurement        |-|


#### Pro

Not supported.

#### Gen 1 switches

||1PM|[1L]|[Plug]|[PlugS]|2|i3|[UNI]|
|-|-|-|-|-|-|-|-|
|Switch & Co.<sup>1</sup>|✓|✓|✓|✓|✓|✗|✓|
|Stateless Input<sup>2</sup>|✓|✓|✗|✗|✓|✓|✓|
|Sensors<sup>3</sup>|✓|✓|✗|✗|✓|✓|✓|
|Temperature/Humidity measurement|✓<sup>4</sup>|✗|✗|✗|✗|✗|✓|
|Garage door opener|✓|✗|✗|✗|✓|✗|✓|
|Roller shutter mode|✗|✗|✗|✗|✗|✗|✗|
|Power measurement|✓|-|✓|✓|✗|✗|✗|

#### Gen 1 light bulbs / led strips

||[Duo]|[Duo RGBW]|[Vintage]|[RGBW2]|
|-|-|-|-|-|
|Brightness control|✓|✓|✓|✓|
|CCT|✓|✗|✗|✓|
|RGB(W)|✗|✓|✗|✓|
|Power measurement|-|-|-|-|

_Notes:_  
_✓: supported_  
_-: possible but not supported yet_  
_✗: not possible_  
_1: includes lock, outlet and valve_  
_2: includes doorbell_  
_3: includes motion, occupancy, contact, smoke, leak, carbon monoxide, carbon dioxide_  
_4: with [Sensor AddOn/Shelly Plus AddOn](https://shop.shelly.cloud/temperature-sensor-addon-for-shelly-1-1pm-wifi-smart-home-automation#312)_ and DS18B20 sensor(s) (maximum 5 for Shelly Plus Addon, maximum 3 for Sensor AddOn) or 1 DHT sensor  
_5: needs the AddOn, on Shelly 1 without temperature sensors_

Features that are not yet supported:
 * Cloud connections: no Shelly Cloud, no MQTT
 * Remote actions (web hooks)
 * Valve with timer support

## Quick Start

### Installation

This is a maintained fork: see [releases](https://github.com/vistalba/shelly-homekit/releases) for firmware and
[vendor/README.md](vendor/README.md) for what it is made of.

The file is named after the device, the ending is `.zip`:

| Device | File |
|---|---|
| Shelly 1 | `shelly-homekit-Shelly1` |
| Shelly 1L | `shelly-homekit-Shelly1L` |
| Shelly 1PM | `shelly-homekit-Shelly1PM` |
| Shelly 2 | `shelly-homekit-Shelly2` |
| Shelly 2.5 | `shelly-homekit-Shelly25` |
| Shelly i3 | `shelly-homekit-ShellyI3` |
| Shelly Plug | `shelly-homekit-ShellyPlug` |
| Shelly Plug S | `shelly-homekit-ShellyPlugS` |
| Shelly UNI | `shelly-homekit-ShellyUNI` |
| Shelly Duo | `shelly-homekit-ShellyDuo` |
| Shelly Duo RGBW | `shelly-homekit-ShellyColorBulb` |
| Shelly Vintage | `shelly-homekit-ShellyVintage` |
| Shelly RGBW2 | `shelly-homekit-ShellyRGBW2` |
| Shelly Plus 1 | `shelly-homekit-ShellyPlus1` |
| Shelly Plus 1 Mini | `shelly-homekit-ShellyPlus1Mini` |
| Shelly Plus 1PM | `shelly-homekit-ShellyPlus1PM` |
| Shelly Plus 1PM Mini | `shelly-homekit-ShellyPlus1PMMini` |
| Shelly Plus 2PM | `shelly-homekit-ShellyPlus2PM` |
| Shelly Plus i4, i4 DC | `shelly-homekit-ShellyPlusI4` |
| Shelly Plus Plug S | `shelly-homekit-ShellyPlusPlugS` |
| Shelly Plus RGBW PM | `shelly-homekit-ShellyPlusRGBWPM` |
| Shelly Plus Uni | `shelly-homekit-ShellyPlusUni` |
| Shelly 1 Gen3 | `shelly-homekit-Shelly1Gen3` |
| Shelly 1PM Gen3 | `shelly-homekit-Shelly1PMGen3` |
| Shelly 2PM Gen3 | `shelly-homekit-Shelly2PMGen3` |
| Shelly i4 Gen3 | `shelly-homekit-ShellyI4Gen3` |
| Shelly 1 Mini Gen3 | `shelly-homekit-ShellyMini1Gen3` |
| Shelly 1PM Mini Gen3 | `shelly-homekit-ShellyMini1PMGen3` |
| Shelly Plug S Gen3 | `shelly-homekit-ShellyPlugSGen3` |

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

See our [Wiki](https://github.com/mongoose-os-apps/shelly-homekit/wiki). Not described there yet: [garage door opener](docs/garage-door.md) that stops while moving, [roller shutter mode](docs/roller-shutter.md) with slats, [input modes](docs/input-modes.md).

## Getting Support

If you'd like to report a bug or a missing feature, please use [GitHub issue tracker](https://github.com/mongoose-os-apps/shelly-homekit/issues).

Some of us can be found in the [Gitter chat room](https://gitter.im/shelly-homekit/community).

## Contributions and Development

Code contributions are welcome! Check out [open issues](https://github.com/mongoose-os-apps/shelly-homekit/issues) and feel free to pick one up.

The only thing needed to build is Docker: `tools/build.sh Shelly1`. Tests are described in
[build.yaml](.github/workflows/build.yaml).

## Authors

See [here](AUTHORS.md).

## Support

If you like to show support for the project and support further development, consider a Donation to the current maintainer markib via [Paypal](https://www.paypal.com/donate/?hosted_button_id=RVFA9G5VMXRX8)

## License

This firmware is free software and is distributed under [Apache 2.0 license](LICENSE).

[1]: https://www.shelly.cloud/en/products/shop/1xs1
[+1]: https://www.shelly.cloud/en/products/shop/shelly-plus-1
[+1Mini]: https://www.shelly.cloud/en/products/shop/shelly-plus-1-mini
[+1PMMini]: https://www.shelly.cloud/en/products/shop/shelly-plus-1pm-mini
[+Uni]: https://www.shelly.cloud/en/products/shop/shelly-plus-uni
[Mini1 G3]: https://www.shelly.cloud/en/products/shop/shelly-1-mini-gen-3
[Mini1PM G3]: https://www.shelly.cloud/en/products/shop/shelly-1-pm-mini-gen3
[2PM G3]: https://www.shelly.cloud/en/products/shop/shelly-2pm-gen3
[1PM G3]: https://www.shelly.cloud/en/products/shop/shelly-1pm-gen3
[1 G3]: https://www.shelly.cloud/en/products/shop/shelly-1-gen3
[I4 G3]: https://www.shelly.cloud/en/products/shop/shelly-i4-gen3
[PlugS G3]: https://www.shelly.com/products/shelly-plug-s-gen3
[+1PM]: https://www.shelly.cloud/en/products/shop/shelly-plus-1-pm-2-pack/shelly-plus-1-pm
[+2PM]: https://www.shelly.cloud/en/products/shop/shelly-plus-2-pm
[+RGBWPM]: https://www.shelly.cloud/en/products/shop/shelly-plus-rgbw-pm
[+Plug S]: https://www.shelly.cloud/en/products/shop/shelly-plus-plug-s
[1L]: https://www.shelly.cloud/en/products/shop/shelly-1l
[Plug]: https://www.shelly.cloud/en/products/shop/1xplug
[PlugS]: https://www.shelly.cloud/en/products/shop/shelly-plug-s
[AC]: https://www.shelly.cloud/en-de/products/product-overview/splusi4x1
[DC]: https://www.shelly.cloud/en-de/products/product-overview/shelly-plus-i4-dc
[UNI]: https://www.shelly.cloud/en/products/shop/shelly-uni-1
[RGBW2]: https://www.shelly.cloud/en/products/shop/shelly-rgbw2-1
[Duo RGBW]: https://www.shelly.cloud/en/search?query=%22Shelly+Duo+-+RGBW%22
[Duo]: https://www.shelly.cloud/en/search?query=%22Shelly+Duo%22
[Vintage]: https://www.shelly.cloud/en/search?query=vintage
