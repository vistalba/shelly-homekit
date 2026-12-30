# Roller shutter mode

Available on Shelly 2.5, Plus 2PM and 2PM Gen3: System → Mode → Roller Shutter.

## Calibration

"Calibrate" opens and closes the cover completely and measures how long that takes. End positions are recognized by power consumption.

If that does not work, e.g. because the motor needs very little power, turn on **Manual Calibration** and enter the time needed to close the cover completely, from the moment the relay turns on. The motor must have end switches. Obstructions are not detected in this mode.

## Slats of venetian blinds

**Slat Control** needs a calibrated cover that is displayed as "Roller Shutter". Settings are the same as in stock firmware:

- **Open Time**, **Close Time**: how long slats need to turn from closed to horizontal and back, 0.5 to 30 seconds.
- **Step**: how far one short press of a button turns them, see below.
- **Retain Slat Position**: after the cover has moved to another position, slats turn to where they were before. If this is off, they stay as the movement has left them: horizontal after moving up, closed after moving down. Does not apply if the cover has been opened or closed completely.
- **Precise Slat Position**: if the cover is almost closed, close it completely before turning slats. More accurate because it starts from a known position, but slower.

In HomeKit there is a tilt angle in addition to the position: 0° is horizontal, -90° is closed. A scene can contain both, slats are turned when the cover has arrived. Closing a cover that is already down closes slats.

With input mode "Separate - momentary", a short press turns slats by one step and a long press (one second) moves the cover. While something is moving, any press stops it. In other modes inputs only move the cover.

There is only one motor, positions are calculated from the time it runs. Small errors add up until the cover is opened or closed completely the next time. While it is fully open, slats cannot be turned.
