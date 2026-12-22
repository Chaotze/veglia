# 分析端（Python + uv，多架构：docker buildx --platform linux/amd64,linux/arm64）
FROM python:3.12-slim-bookworm
ARG UV_DEFAULT_INDEX=https://pypi.tuna.tsinghua.edu.cn/simple
ENV UV_DEFAULT_INDEX=${UV_DEFAULT_INDEX}
COPY --from=ghcr.io/astral-sh/uv:latest /uv /usr/local/bin/uv
WORKDIR /app
ENV UV_COMPILE_BYTECODE=1 UV_LINK_MODE=copy
# 动态版本读取 ../shared/VERSION（相对 /app/pyproject.toml → /shared/VERSION）
COPY shared/VERSION /shared/VERSION
COPY analyzer/pyproject.toml analyzer/uv.lock ./
RUN --mount=type=cache,target=/root/.cache/uv uv sync --frozen --no-install-project --no-dev
COPY analyzer/analyzer/ analyzer/
COPY analyzer/README.md ./
# Web 资源由 shared/ 与各端 index.html 在构建期组装（源码布局位于包根 /app/web，api.py 读 parents[1]/web）
COPY shared/assets/web/ web/
COPY shared/web/ web/
COPY analyzer/web/index.html web/index.html
RUN chmod -R a+rX /app/analyzer /app/web /app/README.md /app/pyproject.toml /shared/VERSION
RUN --mount=type=cache,target=/root/.cache/uv uv sync --frozen --no-dev
RUN useradd -r -u 1000 veglia && mkdir -p /data && chown -R veglia /data
USER veglia
ENV VEGLIA_MQTT_HOST=mosquitto VEGLIA_MQTT_PORT=1883 VEGLIA_HTTP_PORT=3882 VEGLIA_DATA_DIR=/data \
    UV_CACHE_DIR=/tmp/uv-cache UV_NO_SYNC=1
EXPOSE 3882
VOLUME /data
CMD ["/app/.venv/bin/veglia-analyzer", "--data-dir", "/data", "--no-webui"]
