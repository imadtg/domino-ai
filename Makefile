.DEFAULT_GOAL := native

NATIVE_CC = gcc
WASM_CC = emcc

ifeq ($(OS), Windows_NT)
export PATH := $(CURDIR)\node_modules\.bin;$(PATH)
RM = del /F /Q
MKDIR_DIST = if not exist dist mkdir dist
MKDIR_DIST_DEV = if not exist dist\dev mkdir dist\dev
NATIVE_EXECUTABLE = out\dominoai.exe
NATIVE_DEBUG_EXECUTABLE = out\dominoai-debug.exe
NATIVE_DEBUG_SANITIZERS =
WASM_ARTIFACTS = dist\index.mjs dist\index.d.mts dist\index.wasm dist\engine.mjs dist\engine.d.ts dist\dev\index.mjs dist\dev\index.d.mts dist\dev\index.wasm dist\dev\engine.mjs dist\dev\engine.d.ts
else
export PATH := $(CURDIR)/node_modules/.bin:$(PATH)
RM = rm -f
MKDIR_DIST = mkdir -p dist
MKDIR_DIST_DEV = mkdir -p dist/dev
NATIVE_EXECUTABLE = out/dominoai.out
NATIVE_DEBUG_EXECUTABLE = out/dominoai-debug.out
NATIVE_DEBUG_SANITIZERS = -fsanitize=address,undefined
WASM_ARTIFACTS = dist/index.mjs dist/index.d.mts dist/index.wasm dist/engine.mjs dist/engine.d.ts dist/dev/index.mjs dist/dev/index.d.mts dist/dev/index.wasm dist/dev/engine.mjs dist/dev/engine.d.ts
endif

WASM_TARGET = dist/index.mjs
WASM_TYPES_NAME = index.d.mts
WASM_DEV_TARGET = dist/dev/index.mjs
ENGINE_TARGET = dist/engine.mjs
ENGINE_TYPES_TARGET = dist/engine.d.ts
ENGINE_DEV_TARGET = dist/dev/engine.mjs
ENGINE_DEV_TYPES_TARGET = dist/dev/engine.d.ts
BUNDLER = bun build
TSC = tsc

NATIVE_CFLAGS = -c -Wall -O3 -flto
NATIVE_LDFLAGS = -O3 -flto -lm

NATIVE_DEBUG_CFLAGS = -c -Wall -O0 -g $(NATIVE_DEBUG_SANITIZERS)
NATIVE_DEBUG_LDFLAGS = -O0 -g $(NATIVE_DEBUG_SANITIZERS) -lm

WASM_COMMON_CFLAGS = -c -Wall -sSHARED_MEMORY
WASM_COMMON_LDFLAGS = -lm -sNO_EXIT_RUNTIME -sEXPORTED_RUNTIME_METHODS=ccall,cwrap,wasmMemory,getValue,setValue -sNO_INVOKE_RUN -sEXPORT_ALL -sWASM_BIGINT -sENVIRONMENT=web,webview,worker -sEXPORT_NAME="createModule" -sMODULARIZE -sEXPORT_ES6 -sSHARED_MEMORY

WASM_CFLAGS = $(WASM_COMMON_CFLAGS) -O3 -flto
WASM_LDFLAGS = $(WASM_COMMON_LDFLAGS) -O3 -flto

WASM_DEV_CFLAGS = $(WASM_COMMON_CFLAGS) -O0 -g
WASM_DEV_LDFLAGS = $(WASM_COMMON_LDFLAGS) -O0 -g -sASSERTIONS -sERROR_ON_WASM_CHANGES_AFTER_LINK

SOURCES = $(wildcard *.c)
HEADERS = $(wildcard *.h)
ENGINE_SOURCES = src/engine.ts
NATIVE_SOURCES = $(filter-out wasm.c,$(SOURCES))
WASM_SOURCES = $(SOURCES)
NATIVE_OBJECTS = $(NATIVE_SOURCES:.c=.native.o)
NATIVE_DEBUG_OBJECTS = $(NATIVE_SOURCES:.c=.native-debug.o)
WASM_OBJECTS = $(WASM_SOURCES:.c=.wasm.o)
WASM_DEV_OBJECTS = $(WASM_SOURCES:.c=.wasm-dev.o)

.PHONY: all native native-debug wasm wasm-prod wasm-dev engine clean clean-native clean-wasm

all: native wasm

native: $(NATIVE_EXECUTABLE)

native-debug: $(NATIVE_DEBUG_EXECUTABLE)

wasm: wasm-prod wasm-dev

wasm-prod: $(WASM_TARGET) $(ENGINE_TARGET) $(ENGINE_TYPES_TARGET)

wasm-dev: $(WASM_DEV_TARGET) $(ENGINE_DEV_TARGET) $(ENGINE_DEV_TYPES_TARGET)

engine: $(ENGINE_TARGET) $(ENGINE_DEV_TARGET) $(ENGINE_TYPES_TARGET) $(ENGINE_DEV_TYPES_TARGET)

$(NATIVE_EXECUTABLE): $(NATIVE_OBJECTS)
	$(NATIVE_CC) $(NATIVE_OBJECTS) $(NATIVE_LDFLAGS) -o $@

$(NATIVE_DEBUG_EXECUTABLE): $(NATIVE_DEBUG_OBJECTS)
	$(NATIVE_CC) $(NATIVE_DEBUG_OBJECTS) $(NATIVE_DEBUG_LDFLAGS) -o $@

$(WASM_TARGET): $(WASM_OBJECTS) | dist
	$(WASM_CC) $(WASM_OBJECTS) $(WASM_LDFLAGS) --emit-tsd $(WASM_TYPES_NAME) -o $@

$(WASM_DEV_TARGET): $(WASM_DEV_OBJECTS) | dist/dev
	$(WASM_CC) $(WASM_DEV_OBJECTS) $(WASM_DEV_LDFLAGS) --emit-tsd $(WASM_TYPES_NAME) -o $@

$(ENGINE_TARGET): $(ENGINE_SOURCES) Makefile | dist
	$(BUNDLER) src/engine.ts --outfile $@ --format esm --external "*.mjs"

$(ENGINE_DEV_TARGET): $(ENGINE_SOURCES) Makefile | dist/dev
	$(BUNDLER) src/engine.ts --outfile $@ --format esm --sourcemap=inline --external "*.mjs"

$(ENGINE_TYPES_TARGET): $(ENGINE_SOURCES) $(WASM_TARGET) tsconfig.json tsconfig.build.json Makefile | dist
	$(TSC) -p tsconfig.build.json

$(ENGINE_DEV_TYPES_TARGET): $(ENGINE_SOURCES) $(WASM_DEV_TARGET) tsconfig.json tsconfig.build.json Makefile | dist/dev
	$(TSC) -p tsconfig.build.json --outDir dist/dev

dist:
	$(MKDIR_DIST)

dist/dev: | dist
	$(MKDIR_DIST_DEV)

%.native.o: %.c $(HEADERS) Makefile
	$(NATIVE_CC) $(NATIVE_CFLAGS) $< -o $@

%.native-debug.o: %.c $(HEADERS) Makefile
	$(NATIVE_CC) $(NATIVE_DEBUG_CFLAGS) $< -o $@

%.wasm.o: %.c $(HEADERS) Makefile
	$(WASM_CC) $(WASM_CFLAGS) $< -o $@

%.wasm-dev.o: %.c $(HEADERS) Makefile
	$(WASM_CC) $(WASM_DEV_CFLAGS) $< -o $@

clean: clean-native clean-wasm

clean-native:
	$(RM) $(NATIVE_OBJECTS) $(NATIVE_DEBUG_OBJECTS) $(NATIVE_EXECUTABLE) $(NATIVE_DEBUG_EXECUTABLE)

clean-wasm:
	$(RM) $(WASM_OBJECTS) $(WASM_DEV_OBJECTS) $(WASM_ARTIFACTS)
