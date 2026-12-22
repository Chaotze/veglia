# 分析端（Python + uv，Web 资源内嵌；多架构：docker buildx --platform linux/amd64,linux/arm64）
FROM python:3.12-slim-bookworm
ARG UV_DEFAULT_INDEX=https://pypi.tuna.tsinghua.edu.cn/simple
ENV UV_DEFAULT_INDEX=${UV_DEFAULT_INDEX}
COPY --from=ghcr.io/astral-sh/uv:latest /uv /usr/local/bin/uv
WORKDIR /app
ENV UV_COMPILE_BYTECODE=1 UV_LINK_MODE=copy
# 动态版本读取 ../shared/VERSION（相对 /app/pyproject.toml → /shared/VERSION）
COPY shared/ /shared/
COPY scripts/ /shared/scripts/
COPY analyzer/pyproject.toml analyzer/uv.lock ./
RUN --mount=type=cache,target=/root/.cache/uv uv sync --frozen --no-install-project --no-dev
COPY analyzer/analyzer/ analyzer/
COPY analyzer/web/index.html /shared/analyzer-web/index.html
COPY analyzer/README.md ./
RUN mkdir -p /app/web && \
    cp -R /shared/assets/web/. /app/web/ && \
    cp /shared/web/ui.css /shared/web/ui.js /shared/web/theme-init.js /app/web/ && \
    cp /shared/analyzer-web/index.html /app/web/index.html && \
    python3 /shared/scripts/embed-web.py py /app/web /app/analyzer/_web_bundle.py && \
    chmod -R a+rX /app/analyzer /app/README.md /app/pyproject.toml /shared/VERSION && \
    rm -rf /app/web
RUN --mount=type=cache,target=/root/.cache/uv uv sync --frozen --no-dev
RUN useradd -r -u 1000 veglia && mkdir -p /data && chown -R veglia /data
USER veglia
ENV VEGLIA_MQTT_HOST=mosquitto VEGLIA_MQTT_PORT=1883 VEGLIA_HTTP_PORT=3882 VEGLIA_DATA_DIR=/data \
    UV_CACHE_DIR=/tmp/uv-cache UV_NO_SYNC=1
EXPOSE 3882
VOLUME /data
CMD ["/app/.venv/bin/veglia-analyzer", "--data-dir", "/data"]
