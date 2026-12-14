# domino-ai

2-player draw dominoes AI written in C, compiled to WebAssembly.

Try it in the browser with [domino-vis](https://domino-vis.vercel.app) ([source](https://github.com/imadtg/domino-vis)).

## Usage

```bash
npm install domino-ai
```

```ts
import createEngine from "domino-ai";

const engine = await createEngine();
engine.initialize({
  turn: 0,
  hands: [
    {
      count: 7,
      knownPieces: [
        { left: 6, right: 6 },
        // ...remaining pieces in your hand
      ],
    },
    { count: 7 },
  ],
});

// result.score is from the side-to-move's perspective (positive favors engine.turn)
const result = engine.bestMove(4);
if (result.status === "success") {
  engine.playMove(result.bestMove);
}

engine.dispose();
```

### Browser Requirements (`SharedArrayBuffer`)

The WASM module uses shared linear memory so searches in a Web Worker can be interrupted from another thread via `Atomics.store(engine.cancelFlag, 0, 1)` (see [tests/cancel-worker.mjs](tests/cancel-worker.mjs) for a minimal Worker example). Pages loading the engine must serve cross-origin isolation headers:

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
