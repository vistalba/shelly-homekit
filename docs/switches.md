# Switches, outlets, locks and valves

"Settings" → "Devices". There is one section for each output.

![Settings of a switch](images/switch.png)

- **Shown in Home as**: switch, outlet, lock or valve. "Not at all" hides it, the web interface and the wall switch still work. For lock, on is unlocked.
- **Kind of valve**: "Irrigation" gives it another icon.
- **Wall switch**: what the input does with the output, see [input modes](input-modes.md).
- **Also a button in HomeKit**: see [Momentary](input-modes.md).
- **Doorbell with lock**: see [input modes](input-modes.md).
- **Turn off automatically**: after the given time, from 0.01 seconds. The time starts again when it is turned on again.

Advanced:

- **After a power cut**: off, on, last state, or the position of the switch (only for toggle switches). After an update or a restart by the web interface the output always is as it was before.
- **Invert input**: for a contact that is normally closed.
- **Invert output**: the relay is off when the switch is on, e.g. for devices that need power in the idle state.
- **Invert state in HomeKit**: only the Home app shows the opposite.
- **LED shows state** (plugs): turn it off if the light disturbs you.

Consumption is shown under "Control" on devices that measure it. The Home app has nothing like that.
