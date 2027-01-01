# Garage door opener

"Settings" → "Devices" → "This device" → "Used as" → "Garage door". The output gives a short pulse, like a push button connected to the opener. Contacts tell whether the door is closed and, if there is a second one, whether it is open.

| | Shelly 1 | Shelly Plus 1 | Shelly 2.5, Shelly Plus 2PM |
|:--|:--|:--|:--|
| "Closed" contact | input | input | input 1 |
| "Open" contact (optional) | Sensor AddOn, without temperature sensors | digital input of the Plus AddOn | input 2 |
| Output | one | one | one, or separate ones for opening and closing |

Without the second contact the door is considered open when **Movement time** is over. With **Swap inputs** the contacts change places.

## Type of the sensors

There are two types of contacts, and the two sensors can be different:

| | Without magnet or pressure | When the door is there |
|:--|:--|:--|
| **Normally open (NO)** | open | closed |
| **Normally closed (NC)** | closed | open |

You do not need to know the type, and depending on the wiring the other one can be the right one. So trust the display: "Advanced" shows what each sensor says at the moment, "Door is closed now" and "Door is open now". Test them one after the other:

1. Move the door until it is completely closed. "Door is closed now" has to say "Yes". If it says "No", choose the other type for this sensor.
2. Move the door until it is completely open. "Door is open now" has to say "Yes", otherwise choose the other type for this one.
3. "Yes" has to change to "No" when the door leaves the position. If it never changes, the sensor or its wiring does not work.
4. Save.

If each position is detected by the sensor of the other one, turn on **Swap inputs**.

## Movement that did not take place

Contacts often bounce for a moment, and a door can spring back a bit at the end. Without protection this would be shown as "closing" or "opening". Both times are under "Advanced", 0 turns them off:

| Setting | Default | What it does |
|:--|:--|:--|
| **Sensor delay** | 0.3 seconds | A change of a sensor only counts after this time |
| **Settling time** | 1 second | After the door has arrived, a sensor that is lost and returns within this time is ignored |

If a door is still shown as moving right after it has arrived, increase the settling time. Commands are always shown at once. Only a movement by remote control or button is shown later, by the delay, or up to the settling time if the door has just arrived. "Door is closed now" and "Door is open now" are not delayed.

## Pulse length

How long the output stays on for each command, like pressing the button of the opener. 300 to 1000 ms is usual, the default is 300 ms.

![Settings of a garage door](images/garage-door.png)

## Pulse while the door is moving

Openers with one input differ in what they do then. The device cannot find out, it only knows the end positions. Set it to what your opener does, otherwise the state is wrong until the door gets to a contact:

| Setting | Default | On | Off |
|:--------|:--------|:---|:----|
| **Stop while opening** | on | stops, the next pulse closes | closes immediately |
| **Stop while closing** | off | stops, the next pulse opens | opens immediately |

These settings change only the state that is shown, not the pulses: one command is always one pulse. If the opener stops first, two commands are needed to turn around.

"Stop while closing" is not available with separate outputs.
