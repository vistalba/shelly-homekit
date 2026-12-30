# Input modes

For switches and lights. Devices with two inputs per output have two additional modes, they behave like the ones without "both inputs".

| Output | Input    | Momentary | Toggle | Edge | Detached | Activation        | Activation Once |
|:-------|:---------|:----------|:-------|:-----|:---------|:------------------|:----------------|
| off    | off → on | on        | on     | on   | -        | on                | on              |
| on     | on → off | -         | off    | off  | -        | restart auto off  | -               |
| off    | on → off | -         | -      | on   | -        | -                 | -               |
| on     | off → on | off       | -      | off  | -        | restart auto off  | -               |

- **Momentary**: for push buttons. With **HomeKit Button** the input is a stateless switch in HomeKit too: a single press toggles the output, double and long presses are only for automations. It takes half a second to tell them apart, the output changes with that delay.
- **Toggle**: for switches that stay in position, output is the same as input.
- **Edge**: like toggle, but every change of the input changes the output. For two-way switches, and if the output is controlled by HomeKit too.
- **Detached**: the input does not change the output, it is an accessory of its own.
- **Activation**: for buttons and motion sensors, together with auto off. Output stays on for that time since the last change.
- **Activation Once**: for external timers, together with auto off. Output stays on for that time after it was turned on, whatever the input does.

If the output is a lock and the input is a detached doorbell, **Doorbell With Lock** combines them: the lock is shown in notifications of the doorbell. The doorbell becomes part of another accessory in HomeKit, its settings and automations need to be set up again there.
