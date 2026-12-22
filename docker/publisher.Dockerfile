# 发布端（headless 版，mongoose 单事件循环：MQTT + HTTP/WS）
# 多架构：docker buildx --platform linux/amd64,linux/arm64
FROM debian:bookworm-slim AS build
RUN apt-get update && apt-get install -y --no-install-recommends gcc libc6-dev && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY publisher/src/ publisher/src/
COPY third_party/mongoose/ third_party/mongoose/
RUN gcc -O2 -std=gnu11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter -Ithird_party/mongoose -Ipublisher/src \
      publisher/src/*.c third_party/mongoose/mongoose.c -o /publisher-bin -lpthread -lm

FROM debian:bookworm-slim
RUN apt-get update && apt-get install -y --no-install-recommends ca-certificates && rm -rf /var/lib/apt/lists/* \
    && useradd -r -u 1000 veglia && mkdir -p /app/web /data && chown -R veglia /data
WORKDIR /app
COPY --from=build /publisher-bin ./publisher
COPY publisher/web/ web/
RUN chmod -R a+rX /app/web
COPY examples/ examples/
USER veglia
ENV HTTP_PORT=3881 MQTT_URL=mqtt://mosquitto:1883 REGION=campus-a DEVICE=pub-01 PUB_MODE=generate TICK_MS=1000
EXPOSE 3881
CMD ["./publisher", "--no-gui"]
