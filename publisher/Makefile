# Veglia 发布端 Makefile（纯后端，WebUI 由浏览器或 desktop/shell 提供）
# 用法：
#   make            构建 build/publisher
#   make run        运行（默认启用 WebUI，自动打开浏览器）
UNAME_S := $(shell uname -s)
CC      ?= cc
BUILD   ?= build
ARCH    ?=
ARCH_FLAG := $(if $(ARCH),-arch $(ARCH),)
MG      := ../third_party/mongoose
VEGLIA_VERSION := $(shell cat ../shared/VERSION 2>/dev/null || echo 0.0.0-dev)
CFLAGS  := -O2 -std=gnu11 -D_GNU_SOURCE -Wall -Wextra -Wno-unused-parameter $(ARCH_FLAG) -I$(MG) -Isrc -DVEGLIA_VERSION=\"$(VEGLIA_VERSION)\"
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

$(BUILD)/publisher: $(OBJS)
	$(CC) $(ARCH_FLAG) -o $@ $^ -lpthread -lm

run: all
	$(BUILD)/publisher --root web --sample-dir ../examples

docker: all

clean:
	rm -rf $(BUILD)
