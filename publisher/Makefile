# Veglia 发布端 Makefile（纯后端，Web 资源内嵌在可执行文件中）
# 用法：
#   make            构建 build/publisher（生成并编译内嵌 Web 资源）
#   make run        运行（仅监听 HTTP/WS，不打开浏览器）
CC      ?= cc
BUILD   ?= build
ARCH    ?=
ARCH_FLAG := $(if $(ARCH),-arch $(ARCH),)
MG      := ../third_party/mongoose
VEGLIA_VERSION := $(shell cat ../shared/VERSION 2>/dev/null || echo 0.0.0-dev)
CFLAGS  := -O2 -std=gnu11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter $(ARCH_FLAG) -I$(MG) -Isrc -DVEGLIA_VERSION=\"$(VEGLIA_VERSION)\"
SRCS    := $(wildcard src/*.c)
OBJS    := $(patsubst src/%.c,$(BUILD)/%.o,$(SRCS)) $(BUILD)/mongoose.o
WEB_SRC := $(shell find web -type f 2>/dev/null)
WEB_C   := $(BUILD)/embedded_web.c
PYTHON  ?= python3

.PHONY: all run clean

all: $(BUILD)/publisher

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/%.o: src/%.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/mongoose.o: $(MG)/mongoose.c | $(BUILD)
	$(CC) $(CFLAGS) -c $< -o $@

$(WEB_C): $(WEB_SRC) ../scripts/embed-web.py | $(BUILD)
	$(PYTHON) ../scripts/embed-web.py c web $@

$(BUILD)/embedded_web.o: $(WEB_C)
	$(CC) $(CFLAGS) -c $< -o $@

$(BUILD)/publisher: $(OBJS) $(BUILD)/embedded_web.o
	$(CC) $(ARCH_FLAG) -o $@ $^ -lpthread -lm

run: all
	$(BUILD)/publisher --sample-dir ../examples

clean:
	rm -rf $(BUILD)
