CC := gcc
CFLAGS := -std=c11 -Wall -Wextra -pedantic -g
SRC_DIR := src
BUILD_DIR := build
BISON_OUTPUT := $(BUILD_DIR)/csvsql.tab.c
LEX_OUTPUT := $(BUILD_DIR)/lex.yy.c
BIN := csvsql

all: $(BIN)

$(BIN): $(BISON_OUTPUT) $(LEX_OUTPUT) $(SRC_DIR)/ast.c $(SRC_DIR)/executor.c $(SRC_DIR)/main.c
	$(CC) $(CFLAGS) -I$(SRC_DIR) -I$(BUILD_DIR) $(BISON_OUTPUT) $(LEX_OUTPUT) $(SRC_DIR)/ast.c $(SRC_DIR)/executor.c $(SRC_DIR)/main.c -o $@

$(BISON_OUTPUT): $(SRC_DIR)/csvsql.y $(SRC_DIR)/ast.h
	mkdir -p $(BUILD_DIR)
	bison -d -o $@ $<

$(LEX_OUTPUT): $(SRC_DIR)/csvsql.l $(BISON_OUTPUT)
	mkdir -p $(BUILD_DIR)
	flex -o $@ $<

clean:
	rm -rf $(BUILD_DIR) $(BIN)

.PHONY: all clean
