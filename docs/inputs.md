# Inputs: buttons, doorbells and sensors

An input is an accessory of its own if its [wall switch mode](input-modes.md) is "Detached", or if the device has no output that belongs to it. **Used as** decides what it is in HomeKit:

| Used as | For |
|:--|:--|
| Button | Starts scenes: single, double and long press |
| Doorbell | Notification on your devices, chime on HomePods |
| Motion, occupancy, contact, leak, smoke, carbon monoxide and dioxide sensor | Anything that closes a contact |
| Not used | Hides the input |

## Buttons and doorbells

![Settings of a button](images/button.png)

**Kind of switch**:

- **Momentary**: for push buttons. Single, double and long press.
- **Toggle, on = off = single press**: for switches that stay in position, every change is a single press.
- **Toggle, on = single, off = double**: two different actions for the two positions.

Assign actions in the Home app, in the settings of the accessory. Without a home hub nothing happens.

## Sensors

![Settings of a sensor](images/motion-sensor.png)

**Signal**:

- **Level**: the sensor is active as long as the input is on.
- **Pulse**: it is active when the input turns on, and stays so for **Idle time** after the last pulse.

**Invert input** (Advanced) is for contacts that are normally closed.

Do not rely on this for smoke or gas: the device needs power, WiFi and a hub to notify you. Use certified detectors with their own alarm.
