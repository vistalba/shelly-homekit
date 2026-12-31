# Vendored components

Everything the firmware is built from lives in this repository, so that it can be patched and rebuilt
without the (largely unmaintained) upstream repositories.

## Maintained components

These have active upstreams, `tools/check-versions.py` tells when there are new releases. Every week,
`.github/workflows/update-libraries.yaml` does that, applies the update and opens a pull request. It fails if that is
not possible, for example because one of our patches does not apply anymore. Nothing is merged automatically.

That needs "Settings" → "Actions" → "General" → "Allow GitHub Actions to create and approve pull requests", and scheduled
workflows only run on the default branch. Pull requests that have been closed are not opened again for the same version.

| Component | Used for | Version | Update |
|---|---|---|---|
| [Mongoose](https://github.com/cesanta/mongoose) | HTTP, WebSocket, DNS, mDNS, SNTP on all devices | see `libs/mongoose/mos.yml` | `tools/update-mongoose.sh VERSION` |
| [mbedTLS](https://github.com/Mbed-TLS/mbedtls) 3.6 LTS | Cryptography on ESP8266 | see `libs/mbedtls/mbedtls/include/mbedtls/build_info.h` | `tools/update-mbedtls.sh VERSION` |
| [ESP-IDF](https://github.com/espressif/esp-idf) 5.5 | SDK of ESP32, incl. WiFi, LwIP and mbedTLS | see `mongoose-os/tools/docker/esp32/Dockerfile` | `IDF_VERSION` there and the tag in `mongoose-os/platforms/esp32*/sdk.version` |

After that build and run the tests, just push a branch: `.github/workflows/build.yaml`.

## Vulnerabilities

`.github/workflows/check-cves.yaml` runs `tools/check-cves.py` every day: it looks for vulnerabilities of all components,
including those below, and opens an issue for each that has not been assessed in [CVES.md](CVES.md) yet.

## Not maintained by anyone else

* **ESP8266 NONOS SDK 3.0.6** (WiFi driver, parts are binary only). There are no updates from Espressif and the binary
  parts cannot be fixed here.
* **LwIP 1.4** in `libs/lwip/src/esp8266/sdk_lwip`: version for that SDK. Known problems have been fixed here by
  backporting changes from LwIP 2.x, `tests/lwip` sends it random packets to find new ones. LwIP 2.x cannot
  be used directly because the binary parts of the SDK depend on internals of this one.
* **HomeKit ADK** has been archived by Apple.
* **Mongoose OS** and its libraries, see below. We only have the parts that are used.

## Imported revisions

Many of these have been changed since, `git log vendor/<component>` shows how.

| Component | Origin | Revision |
|---|---|---|
| mongoose-os | https://github.com/markirb/mongoose-os | 0a0bba9651cb606c7c8ba444a91d239c8c126c67 |
| libs/adc | https://github.com/mongoose-os-libs/adc | 80bd7797e66c9c9568ce11cdc9b639d28c6ae831 |
| libs/adc/src/esp32c3 | new, API of ESP-IDF 5.5 | |
| libs/ade7953 | https://github.com/mongoose-os-libs/ade7953 | 03a82d833386325649d2975f8a1e913d803b37d2 |
| libs/core | https://github.com/markirb/core | 7d865fdb16699cccf235a19123ecec5d6b6c80e0 |
| libs/dht | https://github.com/mongoose-os-libs/dht | 35a6ffc29152c7944b2552150f2039f44c142cfa |
| libs/dns-sd | https://github.com/mongoose-os-libs/dns-sd | f4f4b20b4340f36e79dbe2598abd6920ef269cb7 |
| libs/ethernet | https://github.com/mongoose-os-libs/ethernet | 610303936a464830842a5c86f0a7f10ab495af53 |
| libs/file-logger | https://github.com/mongoose-os-libs/file-logger | 2a759c733105d5f334dc7a80565c819b81c5b90e |
| libs/freertos | https://github.com/mongoose-os-libs/freertos | 7353be33725f625eeed81440fd4ea1c1b55afe87 |
| libs/homekit-adk | https://github.com/mongoose-os-libs/homekit-adk | 66d912572b8c893ca6264c4c74bd7bcb6e655bbe |
| libs/http-server | https://github.com/mongoose-os-libs/http-server | 99b56d05d28e6e939dca3bd92d0a1bfea2d6507f |
| libs/i2c | https://github.com/mongoose-os-libs/i2c | cd740fa1b33b4b01bacc5a86a51fbe5d27c33f9c |
| libs/i2c/src/esp32c3 | https://github.com/markirb/i2c | b665d92fa00fe93e4cb59fb6ac673ccda0c94436 |
| libs/lwip | https://github.com/mongoose-os-libs/lwip | 7dc363628a906f77adf894127a5e273e96673573 |
| libs/mbedtls (integration) | https://github.com/mongoose-os-libs/mbedtls | 06963a1e31fb77af9bd3a1f09f6fa70f964a75d4 |
| libs/mongoose (integration, mostly rewritten) | https://github.com/mongoose-os-libs/mongoose | 24f3c520fdfd5d7c33ff2734d4be42aab75107e9 |
| libs/neopixel | https://github.com/mongoose-os-libs/neopixel | 7f1d279178567ed4351079a3e220282123290234 |
| libs/onewire | https://github.com/mongoose-os-libs/onewire | e3771b89e5bc3a98d5324a908f485f5fd298f922 |
| libs/ota-common | https://github.com/mongoose-os-libs/ota-common | 74d0ccabe58ebb30feffa823869f35509c94b6a4 |
| libs/ota-http-server | https://github.com/mongoose-os-libs/ota-http-server | 6adb6f6bf66390a6adf7defb2f85c1f7d3aaea60 |
| libs/pwm | https://github.com/shelly-homekit-mos/pwm | a73ce400b4d9a12cf26cace31e4024ac9c702b0f |
| libs/rpc-common | https://github.com/mongoose-os-libs/rpc-common | 406ce5d187b3eb6979b7e5205e728b5dcc84463e |
| libs/rpc-service-config | https://github.com/mongoose-os-libs/rpc-service-config | fd7de7b3141114bc42e4c578a9bea9c27e2b4636 |
| libs/rpc-service-fs | https://github.com/mongoose-os-libs/rpc-service-fs | 39437663b14759671a37e9670a46c65e5519c369 |
| libs/rpc-uart | https://github.com/mongoose-os-libs/rpc-uart | d58fee363e9e7176d9079b37c8ecfde1d5a2a3dd |
| libs/rpc-ws | https://github.com/mongoose-os-libs/rpc-ws | 622229af41009f2f38a3373e0d95c05fc5c3c382 |
| libs/sntp | https://github.com/mongoose-os-libs/sntp | fdea2f35a3d2fb20bc590960a053eefcd67600ba |
| libs/vfs-common | https://github.com/mongoose-os-libs/vfs-common | 9b93211dd6bc00768d8157ab9f7b3bfc41c36202 |
| libs/vfs-dev-part | https://github.com/mongoose-os-libs/vfs-dev-part | 0fb3ae262f50f4847bcc487d7f1101e89e1656ed |
| libs/vfs-fs-lfs | https://github.com/markirb/vfs-fs-lfs | 02e256b0803a1d2bc20751765ab0f0bdc5bb1b39 |
| libs/vfs-fs-spiffs | https://github.com/mongoose-os-libs/vfs-fs-spiffs | 926cb85944b15956a2cfade4a17a0f4858b0e199 |
| libs/wifi | https://github.com/mongoose-os-libs/wifi | 417e3e8be6d09e5e807c55148d746db96939e613 |
