# Temperature sensors

Sensors connected to an AddOn (1, 1PM, Plus models) or to the Uni are recognized when the device starts. Connect them while the device has no power. **Warning:** the AddOn of devices of the first generation, and all connections of devices without an AddOn, can carry mains voltage.

![Settings of a temperature sensor](images/temperature-sensor.png)

- **Unit**: only for the web interface and accessories that show it. The Home app uses the setting of your phone.
- **Correction**: is added to the measured value, e.g. -0.5.
- **Measure every** (Advanced): time between two measurements.

DS18B20 (several) and DHT21/DHT22 (one, with humidity) are supported. If a sensor does not appear, look at the [log](log.md) after a restart.
