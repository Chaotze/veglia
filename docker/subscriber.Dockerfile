# 订阅端（Go 静态单文件，Web 资源内嵌；多架构：docker buildx --platform linux/amd64,linux/arm64）
FROM golang:1.27-alpine AS build
ARG GOPROXY=https://goproxy.cn,direct
ENV GOPROXY=${GOPROXY}
WORKDIR /src
COPY shared/ shared/
COPY scripts/ scripts/
COPY subscriber/ subscriber/
RUN VERSION="$(cat shared/VERSION)" && \
    (command -v python3 >/dev/null 2>&1 || apk add --no-cache python3 >/dev/null) && \
    bash scripts/sync-web.sh && \
    cd subscriber && CGO_ENABLED=0 go build -trimpath -ldflags="-s -w -X main.Version=${VERSION}" -o /out/subscriber .

FROM alpine:3.21
RUN adduser -D -u 1000 veglia && chown -R veglia /app
WORKDIR /app
COPY --from=build /out/subscriber .
USER veglia
ENV VEGLIA_MQTT_URL=mqtt://mosquitto:1883 VEGLIA_HTTP_PORT=3883
EXPOSE 3883
CMD ["./subscriber"]
