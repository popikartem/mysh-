CC ?= gcc
STD := -std=c23
WARN := -Wall -Wextra -Wpedantic
DEFS := -D_POSIX_C_SOURCE=200809L
CFLAGS := $(STD) $(WARN) $(DEFS) -O2
DEBUG_CFLAGS := $(STD) $(WARN) $(DEFS) -g -O0 -fsanitize=address,undefined -fno-omit-frame-pointer

SRC_DIR := src
OBJ_DIR := build
DBG_DIR := build-debug

SRCS := $(wildcard $(SRC_DIR)/*.c)
OBJS := $(patsubst $(SRC_DIR)/%.c,$(OBJ_DIR)/%.o,$(SRCS))
DBG_OBJS := $(patsubst $(SRC_DIR)/%.c,$(DBG_DIR)/%.o,$(SRCS))

TARGET := mysh
DEBUG_TARGET := mysh-debug

.PHONY: all debug clean test

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^

$(OBJ_DIR)/%.o: $(SRC_DIR)/%.c | $(OBJ_DIR)
	$(CC) $(CFLAGS) -I$(SRC_DIR) -c $< -o $@

$(OBJ_DIR):
	mkdir -p $(OBJ_DIR)

debug: $(DEBUG_TARGET)

$(DEBUG_TARGET): $(DBG_OBJS)
	$(CC) $(DEBUG_CFLAGS) -o $@ $^

$(DBG_DIR)/%.o: $(SRC_DIR)/%.c | $(DBG_DIR)
	$(CC) $(DEBUG_CFLAGS) -I$(SRC_DIR) -c $< -o $@

$(DBG_DIR):
	mkdir -p $(DBG_DIR)

test: $(TARGET)
	bash tests/run_tests.sh ./$(TARGET)

clean:
	rm -rf $(OBJ_DIR) $(DBG_DIR) $(TARGET) $(DEBUG_TARGET)
