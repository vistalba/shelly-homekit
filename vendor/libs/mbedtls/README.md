# mbedTLS

`mbedtls/` is an unmodified release (except for the default configuration, which is removed) of [mbedTLS](https://github.com/Mbed-TLS/mbedtls)
(LTS branch), to update it run `tools/update-mbedtls.sh <version>`.
It is used on ESP8266 and Ubuntu, ESP32 uses the one that is a part of ESP-IDF.

The configuration is in `include/mbedtls/mbedtls_config.h`.
