# Mongoose 7

[Mongoose](https://github.com/cesanta/mongoose) networking library and what is needed to use it in Mongoose OS.

| | |
|---|---|
| `src/mongoose7.c`, `include/mongoose7/` | Library itself, not modified |
| `include/mongoose_config.h` | Its configuration |
| `src/mg_net_lwip.c` | Network layer on top of the LwIP raw API, for ESP8266 and ESP32 |
| `src/esp8266/mg_hash_esp8266.c` | Uses hash functions of ROM and mbedTLS on ESP8266 to save space |
| `src/mgos_mongoose_net_posix.c` | The same for Linux |
| `src/mgos_http_util.c`, `src/mgos_dns.c` | Helpers |

## Updating

    tools/update-mongoose.sh 7.25

Then build everything and run the tests, see `.github/workflows/build.yaml`. What can break is `src/mg_net_lwip.c`
since it replaces a part of the library, and `vendor/libs/http-server`: it takes over connections in order to receive
files of any size.

## License

GPL-2.0-only or commercial, see [LICENSE](LICENSE). This has not changed since 6.x, which has been used before.
