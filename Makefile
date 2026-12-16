.DEFAULT_GOAL := native

NATIVE_CC = gcc
WASM_CC = emcc
TSC = tsc

SRC_DIR = src
BUILD_DIR = build
OUT_DIR = out

ifeq ($(OS), Windows_NT)
export PATH := $(CURDIR)\node_modules\.bin;$(PATH)
RM = del /F /Q
CLEAN = $(RM) $(subst /,\,$(1))
MKDIR_BUILD = if not exist $(BUILD_DIR) mkdir $(BUILD_DIR)
MKDIR_OUT = if not exist $(OUT_DIR) mkdir $(OUT_DIR)
MKDIR_DIST = if not exist dist mkdir dist
MKDIR_DIST_DEV = if not exist dist\dev mkdir dist\dev
MKDIR_WASM_NODE_STAGE = if not exist $(BUILD_DIR)\wasm-node mkdir $(BUILD_DIR)\wasm-node
MKDIR_WASM_DEV_NODE_STAGE = if not exist $(BUILD_DIR)\wasm-dev-node mkdir $(BUILD_DIR)\wasm-dev-node
NATIVE_TARGET = $(OUT_DIR)\dominoai.exe
NATIVE_DEBUG_TARGET = $(OUT_DIR)\dominoai-debug.exe
NATIVE_DEBUG_SANITIZERS =
WASM_ARTIFACTS = dist\index.mjs dist\index.d.mts dist\index.node.mjs dist\index.node.d.mts dist\index.wasm dist\core.js dist\core.d.ts dist\engine.js dist\engine.d.ts dist\engine.node.js dist\engine.node.d.ts dist\dev\index.mjs dist\dev\index.d.mts dist\dev\index.node.mjs dist\dev\index.node.d.mts dist\dev\index.wasm dist\dev\core.js dist\dev\core.d.ts dist\dev\engine.js dist\dev\engine.d.ts dist\dev\engine.node.js dist\dev\engine.node.d.ts $(BUILD_DIR)\wasm-node\index.mjs $(BUILD_DIR)\wasm-node\index.d.mts $(BUILD_DIR)\wasm-node\index.wasm $(BUILD_DIR)\wasm-dev-node\index.mjs $(BUILD_DIR)\wasm-dev-node\index.d.mts $(BUILD_DIR)\wasm-dev-node\index.wasm
else
export PATH := $(CURDIR)/node_modules/.bin:$(PATH)
RM = rm -f
CLEAN = $(RM) $(1)
MKDIR_BUILD = mkdir -p $(BUILD_DIR)
MKDIR_OUT = mkdir -p $(OUT_DIR)
MKDIR_DIST = mkdir -p dist
MKDIR_DIST_DEV = mkdir -p dist/dev
MKDIR_WASM_NODE_STAGE = mkdir -p $(BUILD_DIR)/wasm-node
MKDIR_WASM_DEV_NODE_STAGE = mkdir -p $(BUILD_DIR)/wasm-dev-node
NATIVE_TARGET = $(OUT_DIR)/dominoai.out
NATIVE_DEBUG_TARGET = $(OUT_DIR)/dominoai-debug.out
NATIVE_DEBUG_SANITIZERS = -fsanitize=address,undefined
WASM_ARTIFACTS = dist/index.mjs dist/index.d.mts dist/index.node.mjs dist/index.node.d.mts dist/index.wasm dist/core.js dist/core.d.ts dist/engine.js dist/engine.d.ts dist/engine.node.js dist/engine.node.d.ts dist/dev/index.mjs dist/dev/index.d.mts dist/dev/index.node.mjs dist/dev/index.node.d.mts dist/dev/index.wasm dist/dev/core.js dist/dev/core.d.ts dist/dev/engine.js dist/dev/engine.d.ts dist/dev/engine.node.js dist/dev/engine.node.d.ts $(BUILD_DIR)/wasm-node/index.mjs $(BUILD_DIR)/wasm-node/index.d.mts $(BUILD_DIR)/wasm-node/index.wasm $(BUILD_DIR)/wasm-dev-node/index.mjs $(BUILD_DIR)/wasm-dev-node/index.d.mts $(BUILD_DIR)/wasm-dev-node/index.wasm
endif

WASM_TARGET = dist/index.mjs
WASM_NODE_TARGET = dist/index.node.mjs
WASM_DEV_TARGET = dist/dev/index.mjs
WASM_DEV_NODE_TARGET = dist/dev/index.node.mjs
WASM_NODE_STAGE = $(BUILD_DIR)/wasm-node
WASM_DEV_NODE_STAGE = $(BUILD_DIR)/wasm-dev-node
ENGINE_TARGET = dist/engine.js
ENGINE_DEV_TARGET = dist/dev/engine.js

NATIVE_CFLAGS = -c -Wall -O3 -flto
NATIVE_LDFLAGS = -O3 -flto

NATIVE_DEBUG_CFLAGS = -c -Wall -O0 -g $(NATIVE_DEBUG_SANITIZERS)
NATIVE_DEBUG_LDFLAGS = -O0 -g $(NATIVE_DEBUG_SANITIZERS)

WASM_EXPORTS = _init_fact,_init_game,_get_playing_moves,_over,_pass,_collapse_piece,_absent_piece,_emit_collapse,_get_fallback_ptr,_get_fallback,_reset_fallback
WASM_COMMON_CFLAGS = -c -Wall -sSHARED_MEMORY
WASM_COMMON_LDFLAGS = -sNO_EXIT_RUNTIME -sEXPORTED_FUNCTIONS=$(WASM_EXPORTS) -sEXPORTED_RUNTIME_METHODS=wasmMemory -sFILESYSTEM=0 -sEXPORT_NAME="createModule" -sMODULARIZE -sEXPORT_ES6 -sSHARED_MEMORY --emit-tsd index.d.mts
WASM_WEB_ENV = -sENVIRONMENT=web,webview,worker
WASM_NODE_ENV = -sENVIRONMENT=node

WASM_CFLAGS = $(WASM_COMMON_CFLAGS) -O3 -flto
WASM_LDFLAGS = $(WASM_COMMON_LDFLAGS) -O3 -flto

WASM_DEV_CFLAGS = $(WASM_COMMON_CFLAGS) -O0 -g
WASM_DEV_LDFLAGS = $(WASM_COMMON_LDFLAGS) -O0 -g -sASSERTIONS -sERROR_ON_WASM_CHANGES_AFTER_LINK

SOURCES = $(wildcard $(SRC_DIR)/*.c)
HEADERS = $(wildcard $(SRC_DIR)/*.h)
ENGINE_SOURCES = $(SRC_DIR)/core.ts $(SRC_DIR)/engine.ts $(SRC_DIR)/engine.node.ts
NATIVE_SOURCES = $(filter-out $(SRC_DIR)/wasm.c,$(SOURCES))
WASM_SOURCES = $(filter-out $(SRC_DIR)/main.c,$(SOURCES))
NATIVE_OBJECTS = $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.native.o,$(NATIVE_SOURCES))
NATIVE_DEBUG_OBJECTS = $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.native-debug.o,$(NATIVE_SOURCES))
WASM_OBJECTS = $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.wasm.o,$(WASM_SOURCES))
WASM_DEV_OBJECTS = $(patsubst $(SRC_DIR)/%.c,$(BUILD_DIR)/%.wasm-dev.o,$(WASM_SOURCES))

.PHONY: all native native-debug wasm wasm-prod wasm-dev clean clean-native clean-wasm

all: native wasm

native: $(NATIVE_TARGET)

native-debug: $(NATIVE_DEBUG_TARGET)

wasm: wasm-prod wasm-dev

wasm-prod: $(WASM_TARGET) $(WASM_NODE_TARGET) $(ENGINE_TARGET)

wasm-dev: $(WASM_DEV_TARGET) $(WASM_DEV_NODE_TARGET) $(ENGINE_DEV_TARGET)

$(NATIVE_TARGET): $(NATIVE_OBJECTS) | $(OUT_DIR)
	$(NATIVE_CC) $(NATIVE_OBJECTS) $(NATIVE_LDFLAGS) -o $@

$(NATIVE_DEBUG_TARGET): $(NATIVE_DEBUG_OBJECTS) | $(OUT_DIR)
	$(NATIVE_CC) $(NATIVE_DEBUG_OBJECTS) $(NATIVE_DEBUG_LDFLAGS) -o $@

$(WASM_TARGET): $(WASM_OBJECTS) | dist
	$(WASM_CC) $(WASM_OBJECTS) $(WASM_LDFLAGS) $(WASM_WEB_ENV) -o $@

$(WASM_NODE_TARGET): $(WASM_OBJECTS) $(WASM_TARGET) scripts/sync-node-glue.mjs | $(WASM_NODE_STAGE) dist
	$(WASM_CC) $(WASM_OBJECTS) $(WASM_LDFLAGS) $(WASM_NODE_ENV) -o $(WASM_NODE_STAGE)/index.mjs
	node scripts/sync-node-glue.mjs $(WASM_NODE_STAGE) dist

$(WASM_DEV_TARGET): $(WASM_DEV_OBJECTS) | dist/dev
	$(WASM_CC) $(WASM_DEV_OBJECTS) $(WASM_DEV_LDFLAGS) $(WASM_WEB_ENV) -o $@

$(WASM_DEV_NODE_TARGET): $(WASM_DEV_OBJECTS) $(WASM_DEV_TARGET) scripts/sync-node-glue.mjs | $(WASM_DEV_NODE_STAGE) dist/dev
	$(WASM_CC) $(WASM_DEV_OBJECTS) $(WASM_DEV_LDFLAGS) $(WASM_NODE_ENV) -o $(WASM_DEV_NODE_STAGE)/index.mjs
	node scripts/sync-node-glue.mjs $(WASM_DEV_NODE_STAGE) dist/dev

$(ENGINE_TARGET): $(ENGINE_SOURCES) $(WASM_TARGET) $(WASM_NODE_TARGET) tsconfig.json tsconfig.build.json Makefile | dist
	$(TSC) -p tsconfig.build.json

$(ENGINE_DEV_TARGET): $(ENGINE_SOURCES) $(WASM_DEV_TARGET) $(WASM_DEV_NODE_TARGET) tsconfig.json tsconfig.build.json Makefile | dist/dev
	$(TSC) -p tsconfig.build.json --outDir dist/dev --inlineSourceMap --inlineSources

$(BUILD_DIR):
	$(MKDIR_BUILD)

$(WASM_NODE_STAGE):
	$(MKDIR_WASM_NODE_STAGE)

$(WASM_DEV_NODE_STAGE):
	$(MKDIR_WASM_DEV_NODE_STAGE)

$(OUT_DIR):
	$(MKDIR_OUT)

dist:
	$(MKDIR_DIST)

dist/dev: | dist
	$(MKDIR_DIST_DEV)

$(BUILD_DIR)/%.native.o: $(SRC_DIR)/%.c $(HEADERS) Makefile | $(BUILD_DIR)
	$(NATIVE_CC) $(NATIVE_CFLAGS) $< -o $@

$(BUILD_DIR)/%.native-debug.o: $(SRC_DIR)/%.c $(HEADERS) Makefile | $(BUILD_DIR)
	$(NATIVE_CC) $(NATIVE_DEBUG_CFLAGS) $< -o $@

$(BUILD_DIR)/%.wasm.o: $(SRC_DIR)/%.c $(HEADERS) Makefile | $(BUILD_DIR)
	$(WASM_CC) $(WASM_CFLAGS) $< -o $@

$(BUILD_DIR)/%.wasm-dev.o: $(SRC_DIR)/%.c $(HEADERS) Makefile | $(BUILD_DIR)
	$(WASM_CC) $(WASM_DEV_CFLAGS) $< -o $@

clean: clean-native clean-wasm

clean-native:
	$(call CLEAN,$(NATIVE_OBJECTS) $(NATIVE_DEBUG_OBJECTS) $(NATIVE_TARGET) $(NATIVE_DEBUG_TARGET))

clean-wasm:
	$(call CLEAN,$(WASM_OBJECTS) $(WASM_DEV_OBJECTS) $(WASM_ARTIFACTS))
