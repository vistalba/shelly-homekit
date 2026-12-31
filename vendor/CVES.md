# Assessed vulnerabilities

`.github/workflows/check-cves.yaml` runs `tools/check-cves.py` every day and opens an issue for each vulnerability of
our [components](README.md) that is not in this list. Those that are not in the version we use, according to osv.dev, do
not need to be here.

To add one: a line in the table, the first column has to be the ID.

| ID | Component | Result | Why |
|---|---|---|---|
| CVE-2025-71472 | littlefs | Fixed here | Division by zero with a damaged file system. Patched in `lfs.c`, there is no release with a fix. |
| CVE-2026-113783 | ESP-IDF, LwIP | Fixed | In ESP-IDF 5.5.6, we use a later one. |
| CVE-2026-133944 | LwIP | Fixed here | DNS client reads beyond the name it has asked for. ESP32: `0002-lwip-cve.patch`, was reachable during "Revert to stock" only. ESP8266: not affected, DNS client of LwIP is not used. |
| CVE-2026-147165 | LwIP | Fixed here | ESP32: `0002-lwip-cve.patch`. ESP8266: not affected. |
| CVE-2026-147166 | LwIP | Fixed here | ESP32: `0002-lwip-cve.patch`. ESP8266: patched in `libs/lwip`. |
| CVE-2026-45160 | LwIP | Fixed | ESP32: in ESP-IDF 5.5.5. ESP8266: patched in `libs/lwip`. |
| CVE-2026-25832 | mbedTLS | Fixed | In 3.6.8, both platforms have it. |
| CVE-2026-73064 | mbedTLS | Fixed | In 3.6.8, both platforms have it. |
| CVE-2026-63659 | mbedTLS | Not affected | Is about lib60870, which uses mbedTLS. |
| CVE-2026-64860 | ESP-IDF | Not affected | mDNS component of ESP-Protocols, we have our own mDNS. |
| CVE-2026-112062 | LwIP | Not affected | mDNS responder is not a part of the firmware. |
| CVE-2026-119053 | LwIP | Not affected | SNMP is not a part of the firmware. |
| CVE-2026-8836 | LwIP | Not affected | SNMP is not a part of the firmware. |
| CVE-2026-148995 | LwIP | Not affected | MQTT client is not a part of the firmware. |
| CVE-2026-87121 | LwIP | Not affected | MQTT client is not a part of the firmware. |
| CVE-2026-15340 | LwIP | Not affected | SMTP client is not a part of the firmware. |
| CVE-2026-91018 | LwIP | Not affected | 6LoWPAN is not a part of the firmware. |
| CVE-2020-22284 | LwIP | Not affected | 6LoWPAN is not a part of the firmware. |
| CVE-2020-22283 | LwIP | Not affected | ICMPv6: fixed in 2.1.3, ESP8266 has no IPv6. |
| CVE-2014-4883 | LwIP | Not affected | DNS client of LwIP 1.4 is not used. |
| CVE-2026-125413 | LwIP | Not affected | Is about Apache Mynewt. |
| CVE-2026-74222 | LwIP | Not affected | Is about U-Boot. |
| CVE-2026-129490 | littlefs | Not affected | Only with `LFS_MIGRATE`, which we do not use. |
| CVE-2026-137031 | littlefs | Not affected | Is about arduino-esp32. |
| CVE-2026-126978 | HomeKit ADK | Not affected | Is about the Philips Hue Bridge, the function does not exist here. |
| CVE-2026-126979 | HomeKit ADK | Not affected | Is about the Philips Hue Bridge, the function does not exist here. |
| OSV-2022-937 | Mongoose | Not affected | TCP/IP stack of Mongoose is not used. |
