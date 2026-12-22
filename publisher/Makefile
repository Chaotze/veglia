# Veglia 发布端 Makefile
# 用法：
#   make            桌面版（macOS 自动启用 webview；Linux 需 gtk+-3.0 + webkit2gtk-4.1）
#   make WEBVIEW=0  headless 版（仅 mongoose，容器使用）
#   make run        以 headless 方式运行（配合 docker compose 的 mosquitto）
UNAME_S := $(shell uname -s)
WEBVIEW ?= auto
ifeq ($(WEBVIEW),auto)
  ifeq ($(UNAME_S),Darwin)
    WEBVIEW := 1
  else
    WEBVIEW := 0
  endif
endif

CC      ?= cc
CXX     ?= c++
BUILD   ?= build
ARCH    ?=
ARCH_FLAG := $(if $(ARCH),-arch $(ARCH),)
MG      := ../third_party/mongoose
VEGLIA_VERSION := $(shell cat ../shared/VERSION 2>/dev/null || echo 0.0.0-dev)
WV      := ../third_party/webview
CFLAGS  := -O2 -std=gnu11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter $(ARCH_FLAG) -I$(MG) -Isrc -DVEGLIA_VERSION=\"$(VEGLIA_VERSION)\"
ifeq ($(WEBVIEW),1)
  CFLAGS += -DVEGLIA_GUI -I$(WV)/include
endif
SRCS    := $(wildcard src/*.c)
OBJS    := $(patsubst src/%.c,$(BUILD)/%.o,$(SRCS)) $(BUILD)/mongoose.o

.PHONY: all run clean docker

all: $(BUILD)/publisher

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/%.o: src/%.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/mongoose.o: $(MG)/mongoose.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

ifeq ($(WEBVIEW),1)
ifeq ($(UNAME_S),Darwin)
GUI_CFLAGS :=
GUI_LIBS   := -framework WebKit -ldl
# 应用图标：把 Info.plist 与 .icns 作为 __TEXT 段嵌入可执行文件（Finder/程序坞显示图标）
ICON_ICNS := ../shared/assets/icons/Veglia.icns
ICON_PLIST := $(BUILD)/Info.plist
ICON_LDFLAGS := -sectcreate __TEXT __info_plist $(ICON_PLIST) -sectcreate __TEXT __ICON $(ICON_ICNS)
else
GUI_CFLAGS := $(shell pkg-config --cflags gtk+-3.0 webkit2gtk-4.1 2>/dev/null)
GUI_LIBS   := $(shell pkg-config --libs gtk+-3.0 webkit2gtk-4.1 2>/dev/null) -ldl
endif

$(BUILD)/webview.o: $(WV)/src/webview.cc | $(BUILD)
	$(CXX) $(ARCH_FLAG) -std=c++17 -O2 -DWEBVIEW_STATIC $(GUI_CFLAGS) -I$(WV)/include -c $< -o $@

$(BUILD)/Info.plist: ../shared/assets/Info.plist | $(BUILD)
	sed 's/__VEGLIA_VERSION__/$(VEGLIA_VERSION)/g' $< > $@

$(BUILD)/publisher: $(OBJS) $(BUILD)/webview.o $(ICON_PLIST) $(ICON_ICNS)
	$(CXX) $(ARCH_FLAG) $(ICON_LDFLAGS) -o $@ $(OBJS) $(BUILD)/webview.o $(GUI_LIBS) -lpthread
else
$(BUILD)/publisher: $(OBJS)
	$(CC) $(ARCH_FLAG) -o $@ $^ -lpthread -lm
endif

run: all
	$(BUILD)/publisher --no-webui --root web --sample-dir ../examples

docker:
	$(MAKE) WEBVIEW=0

clean:
	rm -rf $(BUILD)
