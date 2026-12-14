FROM espressif/idf:v4.4.7 AS builder
SHELL ["/bin/bash", "-ec"]
RUN apt-get update && apt-get install -y --no-install-recommends jq patch
ENV IDF_COMMIT=38eeba213a
WORKDIR /builder
COPY sources.sh /tmp/
RUN sed -i 's/\r$//' /tmp/sources.sh && bash /tmp/sources.sh
COPY defconfig.pm configs/defconfig.pm
RUN source "$IDF_PATH/export.sh" && ./build.sh -s -t esp32s3 -b idf_libs qio 80m qio_ram pm
FROM scratch
COPY --from=builder /builder/out/tools/sdk/esp32s3/ /
