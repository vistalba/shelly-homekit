# Roller shutter mode

Available on Shelly 2.5, Plus 2PM and 2PM Gen3: "Settings" → "Devices" → "This device" → "Used as" → "Roller shutter".

![Settings of a roller shutter](images/roller-shutter.png)

## Calibration

"Calibrate" opens and closes the cover completely and measures how long that takes. End positions are recognized by power consumption.

If that does not work, e.g. because the motor needs very little power, turn on **Manual calibration** and enter the time needed to close the cover completely, from the moment the relay turns on. The motor must have end switches. Obstructions are not detected in this mode.

## Slats of venetian blinds

**Slat control** needs a calibrated cover that is shown in Home as "Roller shutter". Settings are the same as in stock firmware:

- **Open time**, **Close time**: how long slats need to turn from closed to horizontal and back, 0.5 to 30 seconds.
- **Slat step** (Advanced): how far one short press of a button turns them, see below.
- **Retain slat position**: after the cover has moved to another position, slats turn to where they were before. If this is off, they stay as the movement has left them: horizontal after moving up, closed after moving down. Does not apply if the cover has been opened or closed completely.
- **Precise slat position** (Advanced): if the cover is almost closed, close it completely before turning slats. More accurate because it starts from a known position, but slower.

In HomeKit there is a tilt angle in addition to the position: 0° is horizontal, -90° is closed. A scene can contain both, slats are turned when the cover has arrived. Closing a cover that is already down closes slats.

With "Wall switch" set to "Separate, momentary", a short press turns slats by one step and a long press (one second) moves the cover. While something is moving, any press stops it. In other modes inputs only move the cover.

There is only one motor, positions are calculated from the time it runs. Small errors add up until the cover is opened or closed completely the next time. While it is fully open, slats cannot be turned.
