# 分析端（Python + uv，多架构：docker buildx --platform linux/amd64,linux/arm64）
FROM python:3.12-slim-bookworm
ARG UV_DEFAULT_INDEX=https://pypi.tuna.tsinghua.edu.cn/simple
ENV UV_DEFAULT_INDEX=${UV_DEFAULT_INDEX}
COPY --from=ghcr.io/astral-sh/uv:latest /uv /usr/local/bin/uv
WORKDIR /app
ENV UV_COMPILE_BYTECODE=1 UV_LINK_MODE=copy
COPY analyzer/pyproject.toml analyzer/uv.lock ./
RUN --mount=type=cache,target=/root/.cache/uv uv sync --frozen --no-install-project --no-dev
COPY analyzer/analyzer/ analyzer/
COPY analyzer/README.md ./
RUN chmod -R a+rX /app/analyzer /app/README.md /app/pyproject.toml
RUN --mount=type=cache,target=/root/.cache/uv uv sync --frozen --no-dev
RUN useradd -r -u 1000 veglia && mkdir -p /data && chown -R veglia /data
USER veglia
ENV MQTT_HOST=mosquitto MQTT_PORT=1883 HTTP_PORT=3882 DATA_DIR=/data \
    UV_CACHE_DIR=/tmp/uv-cache UV_NO_SYNC=1
EXPOSE 3882
VOLUME /data
CMD ["/app/.venv/bin/veglia-analyzer", "--data-dir", "/data"]
