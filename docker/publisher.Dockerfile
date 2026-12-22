# 发布端（后端，mongoose 单事件循环：MQTT + HTTP/WS；默认启用 Web UI）
# 多架构：docker buildx --platform linux/amd64,linux/arm64
FROM debian:bookworm-slim AS build
RUN apt-get update && apt-get install -y --no-install-recommends gcc libc6-dev && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY shared/VERSION shared/VERSION
COPY publisher/src/ publisher/src/
COPY third_party/mongoose/ third_party/mongoose/
RUN VEGLIA_VERSION="$(cat shared/VERSION)" && \
    gcc -O2 -std=gnu11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter -DVEGLIA_VERSION=\"$VEGLIA_VERSION\" \
      -Ithird_party/mongoose -Ipublisher/src publisher/src/*.c third_party/mongoose/mongoose.c -o /publisher-bin -lpthread -lm

FROM debian:bookworm-slim
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates && rm -rf /var/lib/apt/lists/* \
    && useradd -r -u 1000 veglia && mkdir -p /app/web /data && chown -R veglia /data
WORKDIR /app
COPY --from=build /publisher-bin ./publisher
# Web 资源由 shared/ 与各端 index.html 在构建期组装
COPY shared/assets/web/ web/
COPY shared/web/ web/
COPY publisher/web/index.html web/index.html
RUN chmod -R a+rX /app/web
COPY examples/ examples/
USER veglia
ENV VEGLIA_HTTP_PORT=3881 VEGLIA_MQTT_URL=mqtt://mosquitto:1883 VEGLIA_REGION=campus-a VEGLIA_DEVICE=pub-01 VEGLIA_PUB_MODE=generate VEGLIA_TICK_MS=1000
EXPOSE 3881
CMD ["./publisher", "--no-webui"]
