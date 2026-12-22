# Linux 构建环境（发布端桌面版 + 分析端 PyInstaller 共用基础）
# docker buildx build --platform linux/amd64,linux/arm64 -t veglia/linux-build docker/
FROM debian:bookworm
RUN apt-get update && apt-get install -y --no-install-recommends \
      gcc g++ make pkg-config libgtk-3-dev libwebkit2gtk-4.1-dev \
      ca-certificates python3 python3-pip python3-venv zip file \
    && rm -rf /var/lib/apt/lists/*
