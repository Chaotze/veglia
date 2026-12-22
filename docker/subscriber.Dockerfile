# 订阅端（Go 静态单文件，多架构：docker buildx --platform linux/amd64,linux/arm64）
FROM golang:1.27-alpine AS build
ARG GOPROXY=https://goproxy.cn,direct
ENV GOPROXY=${GOPROXY}
WORKDIR /src
COPY shared/VERSION /shared/VERSION
COPY subscriber/go.mod subscriber/go.sum ./
RUN go mod download
COPY subscriber/ ./
RUN VERSION="$(cat /shared/VERSION)" && CGO_ENABLED=0 go build -trimpath -ldflags="-s -w -X main.Version=${VERSION}" -o /out/subscriber .

FROM alpine:3.21
RUN adduser -D -u 1000 veglia && mkdir -p /app/web && chown -R veglia /app
WORKDIR /app
COPY --from=build /out/subscriber .
COPY shared/assets/web/ web/
COPY shared/web/ web/
COPY subscriber/web/index.html web/index.html
RUN chmod -R a+rX /app/web
USER veglia
ENV VEGLIA_MQTT_URL=mqtt://mosquitto:1883 VEGLIA_HTTP_PORT=3883
EXPOSE 3883
CMD ["./subscriber", "--no-webui"]
