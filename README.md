# domino-ai

An AI for the domino game written in C, compiled to WebAssembly with a typed TypeScript engine facade.

## Usage

```ts
import createEngine from "domino-ai";

const engine = await createEngine();
engine.initialize({
  turn: engine.selfPlayer,
  hands: [
    { count: 7 },
    {
      count: 7,
      knownPieces: [
        { left: 6, right: 6 },
        // ...remaining pieces in self's hand
      ],
    },
  ],
});

const result = engine.bestMove(4);
if (result.status === "success") {
  engine.playMove(result.bestMove);
}

engine.dispose();
```

### Browser Requirements (`SharedArrayBuffer`)

The WASM module uses shared linear memory (`SharedArrayBuffer`) so searches running in a Web Worker can be interrupted from another thread via `Atomics.store` on `engine.sharedMemory` at `engine.fallbackFlagAddress >>> 2`. Pages loading the engine in browsers must serve cross-origin isolation headers:

- `Cross-Origin-Opener-Policy: same-origin`
- `Cross-Origin-Embedder-Policy: require-corp`

Note: `bestMove()` and `iterativeDeepening()` clear the cancellation flag when a new search starts, so cross-thread cancellations should be written while a search is running.

### 0.2.0 Breaking Changes

- Replaced the low-level Emscripten module export (`createModule` / `DominoAiModule`) with the high-level `createEngine` / `DominoEngine` API.
- Renamed internal C export `get_current_player()` to `get_self()` (exposed as `engine.selfPlayer`).

## Development

WASM bindings (`dist/index.d.mts`) and public declarations (`dist/engine.d.ts`) are generated at build time. After cloning, install JS dependencies and build once (requires Emscripten `emcc` and `bun`):

```bash
bun install
npm run build
bun run typecheck
bun test
```
