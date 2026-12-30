# Build image for ESP32 (classic): Espressif's image of a stable ESP-IDF release
# plus our patches and tools.
#
# Context is the root of the repository:
#   docker build -f vendor/mongoose-os/tools/docker/esp32/Dockerfile .

ARG IDF_VERSION=v5.5.7

FROM espressif/idf:${IDF_VERSION} AS tools
COPY vendor/mongoose-os/src/frozen /src/frozen
COPY vendor/libs/vfs-fs-lfs /src/vfs-fs-lfs
COPY vendor/libs/vfs-fs-spiffs /src/vfs-fs-spiffs
RUN make -C /src/vfs-fs-lfs/tools mklfs FROZEN_PATH=/src/frozen && \
    make -C /src/vfs-fs-spiffs/tools mkspiffs mkspiffs8 FROZEN_PATH=/src/frozen \
      SPIFFS_CONFIG_PATH=/src/vfs-fs-spiffs/include/esp32xx && \
    mkdir /out && cp /src/vfs-fs-lfs/tools/mklfs /src/vfs-fs-spiffs/tools/mkspiffs* /out && \
    rm -f /out/*.c

FROM espressif/idf:${IDF_VERSION}
COPY vendor/mongoose-os/tools/docker/esp32/patches/*.patch /tmp/patches/
RUN cd "$IDF_PATH" && for p in /tmp/patches/*.patch; do patch -p1 --fuzz=0 < "$p" || exit 1; done && \
    rm -rf /tmp/patches
COPY --from=tools /out/ /usr/local/bin/
COPY vendor/mongoose-os/tools/mgos_fw_meta.py /usr/local/bin/
COPY vendor/mongoose-os/tools/serve_core /opt/serve_core
RUN ln -s /opt/serve_core/serve_core.py /usr/local/bin/serve_core.py
