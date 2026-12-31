# Firmware

"Settings" → "System" → "Firmware".

![Firmware](images/firmware.png)

- **Update**: your browser looks for a new version on GitHub and sends it to the device. The device itself does not need the internet. Settings and HomeKit pairing are kept.
- **Previous version**: goes back to the version that was installed before.
- **Install firmware from a file** (Advanced): a ZIP from the [releases](https://github.com/vistalba/shelly-homekit/releases). It has to be the one for your model, others are rejected. Do not unpack it.
- **Revert to stock firmware** (Advanced): the original one by Shelly. Remove the device from the Home app first. If Shelly's version is rejected as "too big", use the one from the mirror.

An update takes one to two minutes, outputs keep their state. Do not disconnect the device during that time. If a new version does not start, the device goes back to the old one by itself.

Installing it for the first time, and by address: [README](../README.md#installation).
