# Web interface

Open the address of the device in a browser, `http://<name>.local` or its IP address. It only works in your own network and does not need the internet, except for looking for new versions.

## First setup

A new device opens a [hotspot](network.md#hotspot). Connect to it (password `shelly-homekit`) and open http://192.168.33.1. The page asks for three things: your WiFi, a password and a name.

![First setup](images/setup.png)

Then the device connects to your WiFi and can be [added to the Home app](homekit.md).

## Control

![Control](images/control.png)

"Control" shows all outputs and sensors. A red dot at "Settings" means that something needs your attention, the page that has it shows the number.

## Settings

![Settings](images/settings.png)

Changes are only applied by "Save". Settings that are rarely needed are under "Advanced", "Help" opens the page of this documentation that belongs to them.

## This device

- **Name**: 1 to 63 letters, numbers or dashes. It is also the address, `http://<name>.local`.
- **Used as** (depends on the model): [switches](switches.md), [roller shutter](roller-shutter.md), [garage door](garage-door.md) or, for RGBW devices, which kind of [light](lights.md) is connected. After a change the accessories are new for the Home app and may have to be sorted into rooms again.
