# domino-ai

2-player draw dominoes AI written in C, compiled to WebAssembly.

Try it in the browser with [domino-vis](https://domino-vis.vercel.app) ([source](https://github.com/imadtg/domino-vis)).

## Usage

Install the package:

```bash
npm install domino-ai
```

Create an engine instance and initialize a game. Each hand specifies its tile `count` plus any `knownPieces` or `absentPieces` (omitting `boneyard` fills it with the remaining tiles):

```ts
import createEngine from "domino-ai";

const engine = await createEngine();
engine.initialize({
  turn: 0,
  hands: [
    {
      count: 7,
      knownPieces: [{ left: 6, right: 6 } /* ...remaining pieces in your hand */],
    },
    { count: 7 },
  ],
});
```

Search with `bestMove(depth)` (or pass `Infinity` for an unlimited-depth search). `result.score` is the expected pip advantage for the side to move (`engine.turn`). Free WASM memory with `dispose()` when done:

```ts
const result = engine.bestMove(4);
if (result.status === "success") {
  engine.playMove(result.bestMove);
}

engine.dispose();
```

### Iterative Deepening, Workers & Runtimes

Use `iterativeDeepening(onProgress)` to stream deeper search results progressively. Because the WASM module uses `SharedArrayBuffer`, another thread can interrupt the ongoing search immediately with `Atomics.store(engine.cancelFlag, 0, 1)` (see [tests/cancel-worker.mjs](tests/cancel-worker.mjs) for a Web Worker example and [tests/node-cancel-worker.mjs](tests/node-cancel-worker.mjs) for Node.js `worker_threads`):

```ts
await engine.iterativeDeepening((progress) => {
  if (progress.status === "ongoing") {
    console.log(progress.depth, progress.searchResult.bestMove, progress.searchResult.score);
  }
});
```

`domino-ai` ships separate conditional exports for browsers/Web Workers (`"browser"` / `"default"`) and Node.js/Bun (`"node"`), sharing the same `.wasm` binary with zero Node built-ins in browser bundles.

Pages loading the engine in browsers must serve cross-origin isolation headers for `SharedArrayBuffer`:

- `Cross-Origin-Opener-Policy: same-origin`
- `Cross-Origin-Embedder-Policy: require-corp`

## Development

Build the native CLI (`gcc`):

```bash
make
```

Build and test the WASM package (requires Emscripten `emcc`; tests use `bun`):

```bash
bun install
npm run build
bun run typecheck
bun test
```
