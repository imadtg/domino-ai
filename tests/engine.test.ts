import { describe, expect, test } from "bun:test";
import { resolve } from "node:path";
import type {
  DominoEngine as PublicDominoEngine,
  EngineOptions,
  GameSetup,
  IterativeDeepeningProgressInfo,
  Piece,
} from "../index.d.ts";

// Satisfy Emscripten's -sENVIRONMENT=web,webview,worker assertion when running tests in Bun
if (typeof (globalThis as Record<string, unknown>).WorkerGlobalScope === "undefined") {
  (globalThis as Record<string, unknown>).WorkerGlobalScope = function WorkerGlobalScope() {};
}

interface EngineModuleExports {
  default: (options?: EngineOptions) => Promise<PublicDominoEngine>;
  createEngine: (options?: EngineOptions) => Promise<PublicDominoEngine>;
  DominoEngine: {
    create(options?: EngineOptions): Promise<PublicDominoEngine>;
    prototype: PublicDominoEngine;
  };
}

function makeStandardSetup(
  selfPieces: Piece[],
  turn = 1,
  opponentCount = 7,
  knownPlayer = 1,
): GameSetup {
  const totalPieces = 28;
  const boneyardCount = totalPieces - selfPieces.length - opponentCount;
  const hands = [
    { pieces: [] as GameSetup["hands"][number]["pieces"], count: opponentCount },
    { pieces: [] as GameSetup["hands"][number]["pieces"], count: opponentCount },
  ];
  hands[knownPlayer] = {
    pieces: selfPieces.map((piece) => ({ piece, presence: "certain" })),
    count: selfPieces.length,
  };
  return {
    turn,
    hands,
    boneyard: { pieces: [], count: boneyardCount },
  };
}

function allDominoes(): Piece[] {
  const pieces: Piece[] = [];
  for (let i = 0; i < 7; i++) {
    for (let j = i; j < 7; j++) {
      pieces.push({ left: i, right: j });
    }
  }
  return pieces;
}

const SELF_HAND: Piece[] = [
  { left: 6, right: 6 },
  { left: 6, right: 5 },
  { left: 5, right: 4 },
  { left: 4, right: 3 },
  { left: 3, right: 2 },
  { left: 2, right: 1 },
  { left: 1, right: 0 },
];

const REPO_ROOT = resolve(import.meta.dir, "..");

const BUNDLES = [
  {
    name: "prod (dist/engine.mjs)",
    enginePath: resolve(REPO_ROOT, "dist/engine.mjs"),
    gluePath: resolve(REPO_ROOT, "dist/index.mjs"),
    wasmPath: resolve(REPO_ROOT, "dist/index.wasm"),
  },
  {
    name: "dev (dist/dev/engine.mjs)",
    enginePath: resolve(REPO_ROOT, "dist/dev/engine.mjs"),
    gluePath: resolve(REPO_ROOT, "dist/dev/index.mjs"),
    wasmPath: resolve(REPO_ROOT, "dist/dev/index.wasm"),
  },
] as const;

for (const bundle of BUNDLES) {
  describe(`DominoEngine [${bundle.name}]`, () => {
    async function loadExports(): Promise<EngineModuleExports> {
      return (await import(bundle.enginePath)) as EngineModuleExports;
    }

    async function loadWasmBinary(): Promise<Uint8Array> {
      return await Bun.file(bundle.wasmPath).bytes();
    }

    test("browser-only bundles contain no Node built-in imports", async () => {
      const glueSource = await Bun.file(bundle.gluePath).text();
      const engineSource = await Bun.file(bundle.enginePath).text();
      for (const source of [glueSource, engineSource]) {
        expect(source).not.toContain("node:module");
        expect(source).not.toContain("createRequire");
        expect(source).not.toContain('require("fs")');
        expect(source).not.toContain("require('fs')");
      }
    });

    test("creates engine with shared memory, expected C constants, and default print handling", async () => {
      const { createEngine, DominoEngine, default: defaultExport } =
        await loadExports();
      expect(defaultExport).toBe(createEngine);

      const wasmBinary = await loadWasmBinary();
      const engine = await DominoEngine.create({ wasmBinary, print: undefined });
      try {
        expect(engine).toBeInstanceOf(DominoEngine);
        expect(engine.sharedMemory).toBeInstanceOf(SharedArrayBuffer);
        expect(engine.fallbackFlagAddress).toBeGreaterThan(0);
        expect(engine.fallbackFlagAddress % 4).toBe(0);
        expect(engine.numberOfPlayers).toBe(2);
        expect(engine.pips).toBe(7);
        expect(engine.selfPlayer).toBe(1);
        expect(engine.boneyardIndex).toBe(2);

        // Passing { print: undefined } must fall back to DEFAULT_PRINT without crashing debugPrint()
        const origLog = console.log;
        const captured: string[] = [];
        console.log = (...args: unknown[]) => captured.push(args.join(" "));
        try {
          engine.initialize(makeStandardSetup(SELF_HAND, 1));
          engine.debugPrint();
        } finally {
          console.log = origLog;
        }
        expect(captured.join("\n")).toContain("moves");
      } finally {
        engine.dispose();
      }
    });

    test("initializes with default selfPlayer, searches bestMove, plays both sides, picks, passes, and detects game over", async () => {
      const logs: string[] = [];
      const { createEngine } = await loadExports();
      const engine = await createEngine({
        wasmBinary: await loadWasmBinary(),
        print: (...args) => logs.push(args.join(" ")),
      });
      try {
        // omit knownPlayer to verify it defaults to SELF (1), not 0
        engine.initialize(makeStandardSetup(SELF_HAND, 1));
        expect(engine.turn).toBe(1);
        expect(engine.isOver).toBe(false);
        expect(engine.handSize(0)).toBe(7);
        expect(engine.handSize(1)).toBe(7);
        expect(engine.handSize(engine.boneyardIndex)).toBe(14);

        const res = engine.bestMove(3);
        expect(res.status).toBe("success");
        if (res.status !== "success") return;

        expect(Number.isFinite(res.score)).toBe(true);
        expect(res.numberOfExploredNodes).toBeGreaterThan(0);
        expect(["left", "right"]).toContain(res.bestMove.side);
        const playedFromHand = SELF_HAND.some(
          (p) =>
            (p.left === res.bestMove.piece.left &&
              p.right === res.bestMove.piece.right) ||
            (p.left === res.bestMove.piece.right &&
              p.right === res.bestMove.piece.left),
        );
        expect(playedFromHand).toBe(true);

        engine.playMove(res.bestMove);
        expect(engine.turn).toBe(0);
        expect(engine.handSize(1)).toBe(6);

        // opponent imperfectPick updates opponent & boneyard sizes
        engine.imperfectPick(2);
        expect(engine.handSize(0)).toBe(9);
        expect(engine.handSize(engine.boneyardIndex)).toBe(12);

        engine.pass();
        expect(engine.turn).toBe(1);

        // self perfectPick updates self & boneyard sizes
        engine.perfectPick({ left: 0, right: 0 });
        expect(engine.handSize(1)).toBe(7);
        expect(engine.handSize(engine.boneyardIndex)).toBe(11);

        engine.debugPrint();
        const combined = logs.join("\n");
        expect(combined).toContain("moves");
        expect(combined).toContain("pass prob =");

        // Exercise side: "right" + isOver === true on a deterministic 1-tile finish
        engine.initialize({
          turn: 0,
          hands: [
            { pieces: [], count: 2 },
            {
              pieces: [{ piece: { left: 6, right: 2 }, presence: "certain" }],
              count: 1,
            },
          ],
          boneyard: { pieces: [], count: 0 },
        });
        engine.playMove({ piece: { left: 5, right: 6 }, side: "left" });
        expect(engine.isOver).toBe(false);
        engine.playMove({ piece: { left: 6, right: 2 }, side: "right" });
        expect(engine.handSize(1)).toBe(0);
        expect(engine.isOver).toBe(true);
      } finally {
        engine.dispose();
      }
    });

    test("supports knownPlayer = 0, domino-vis possible opponent pieces, and clean re-initialization", async () => {
      const { createEngine } = await loadExports();
      const engine = await createEngine({
        wasmBinary: await loadWasmBinary(),
        print: () => {},
      });
      try {
        const remaining = allDominoes().filter(
          (p) =>
            !SELF_HAND.some(
              (s) =>
                (s.left === p.left && s.right === p.right) ||
                (s.left === p.right && s.right === p.left),
            ),
        );

        // Mirror domino-vis setup shape with possible pieces in opponent & boneyard, plus knownPlayer = 0
        engine.initialize(
          {
            turn: 0,
            hands: [
              {
                pieces: SELF_HAND.map((piece) => ({
                  piece,
                  presence: "certain",
                })),
                count: SELF_HAND.length,
              },
              {
                pieces: remaining.map((piece) => ({
                  piece,
                  presence: "possible",
                })),
                count: 7,
              },
            ],
            boneyard: {
              pieces: remaining.map((piece) => ({
                piece,
                presence: "possible",
              })),
              count: 14,
            },
          },
          0,
        );
        const first = engine.bestMove(2);
        expect(first.status).toBe("success");
        engine.playMove({ piece: { left: 6, right: 6 }, side: "left" });
        expect(engine.turn).toBe(1);

        // Re-initialize with a fresh single-tile hand; stale [6|6] snake must not leak
        engine.initialize(makeStandardSetup([{ left: 0, right: 0 }], 1, 1));
        expect(engine.turn).toBe(1);
        const res = engine.bestMove(2);
        expect(res.status).toBe("success");
        if (res.status !== "success") return;
        expect(res.bestMove.piece).toEqual({ left: 0, right: 0 });
      } finally {
        engine.dispose();
      }
    });

    test("iterativeDeepening handles finish, cancelSearch(), final-depth cancellation race, and cross-thread Worker cancellation", async () => {
      const { createEngine } = await loadExports();
      const wasmBinary = await loadWasmBinary();
      const engine = await createEngine({ wasmBinary, print: () => {} });
      try {
        // 1. Tiny endgame reaches "finished" naturally
        const endgameSetup: GameSetup = {
          turn: 1,
          hands: [
            { pieces: [], count: 1 },
            {
              pieces: [{ piece: { left: 2, right: 2 }, presence: "certain" }],
              count: 1,
            },
          ],
          boneyard: { pieces: [], count: 0 },
        };
        engine.initialize(endgameSetup);

        const finishedEvents: IterativeDeepeningProgressInfo[] = [];
        await engine.iterativeDeepening((info) => {
          finishedEvents.push(info);
        });
        expect(finishedEvents.length).toBeGreaterThanOrEqual(2);
        expect(finishedEvents[0]?.status).toBe("ongoing");
        expect(finishedEvents[finishedEvents.length - 1]?.status).toBe(
          "finished",
        );

        // 2. Final-depth cancellation race: cancelSearch() during final ongoing callback must report "interrupted"
        const finalDepth = finishedEvents.filter(
          (e) => e.status === "ongoing",
        ).length;
        const raceEvents: IterativeDeepeningProgressInfo[] = [];
        await engine.iterativeDeepening((info) => {
          raceEvents.push(info);
          if (info.status === "ongoing" && info.depth === finalDepth) {
            engine.cancelSearch();
          }
        });
        expect(raceEvents[raceEvents.length - 1]?.status).toBe("interrupted");

        // 3. Mid-loop cancellation via raw SharedArrayBuffer Atomics.store
        engine.initialize(makeStandardSetup(SELF_HAND, 1));
        const cancelEvents: IterativeDeepeningProgressInfo[] = [];
        const flagView = new Int32Array(engine.sharedMemory);
        const flagIndex = engine.fallbackFlagAddress >>> 2;

        await engine.iterativeDeepening((info) => {
          cancelEvents.push(info);
          if (info.status === "ongoing" && info.depth === 2) {
            Atomics.store(flagView, flagIndex, 1);
          }
        });
        const ongoingDepths = cancelEvents
          .filter((e) => e.status === "ongoing")
          .map((e) => e.depth);
        expect(ongoingDepths).toEqual([1, 2]);
        expect(cancelEvents[cancelEvents.length - 1]?.status).toBe(
          "interrupted",
        );

        // Post-abort recovery on same engine instance
        const recovered = engine.bestMove(2);
        expect(recovered.status).toBe("success");
      } finally {
        engine.dispose();
      }

      // 4. Real cross-thread Worker mid-search cancellation via SharedArrayBuffer Atomics.store
      const workerOutcome = await new Promise<{
        finalStatus: string;
        maxOngoingDepth: number;
        recoveredStatus: string;
        recoveredNodes: number;
      }>((resolvePromise, rejectPromise) => {
        const worker = new Worker(
          new URL("./cancel-worker.ts", import.meta.url).href,
        );
        const timeout = setTimeout(() => {
          worker.terminate();
          rejectPromise(new Error("cross-thread worker cancel timed out"));
        }, 15_000);

        worker.onerror = (err) => {
          clearTimeout(timeout);
          worker.terminate();
          rejectPromise(err);
        };

        worker.onmessage = (event: MessageEvent) => {
          const msg = event.data;
          if (msg.type === "searching") {
            const flagView = new Int32Array(msg.sharedMemory);
            const flagIndex = msg.fallbackFlagAddress >>> 2;
            // Worker is past _reset_fallback() and inside deep C search (depth 4+); flip SAB flag
            setTimeout(() => {
              Atomics.store(flagView, flagIndex, 1);
            }, 15);
          } else if (msg.type === "done") {
            clearTimeout(timeout);
            worker.terminate();
            resolvePromise(msg);
          }
        };

        worker.postMessage({
          bundlePath: bundle.enginePath,
          wasmPath: bundle.wasmPath,
          setup: makeStandardSetup(SELF_HAND, 1),
        });
      });

      expect(workerOutcome.finalStatus).toBe("interrupted");
      expect(workerOutcome.maxOngoingDepth).toBeGreaterThanOrEqual(3);
      expect(workerOutcome.recoveredStatus).toBe("success");
      expect(workerOutcome.recoveredNodes).toBeGreaterThan(0);
    });

    test("validates arguments, preserves state on failed initialize(), guards 0-move positions, avoids heap leaks, and enforces dispose", async () => {
      const { createEngine } = await loadExports();
      const engine = await createEngine({
        wasmBinary: await loadWasmBinary(),
        print: () => {},
      });
      try {
        engine.initialize(makeStandardSetup(SELF_HAND, 1));
        expect(engine.turn).toBe(1);

        // Invalid setups must throw AND preserve the previously valid game state
        expect(() =>
          engine.initialize({
            turn: 0,
            hands: [{ pieces: [], count: 7 }],
            boneyard: { pieces: [], count: 21 },
          }),
        ).toThrow();
        expect(() =>
          engine.initialize(makeStandardSetup(SELF_HAND, 1), 2),
        ).toThrow();
        expect(() =>
          engine.initialize(makeStandardSetup(SELF_HAND, 5)),
        ).toThrow();
        expect(() =>
          engine.initialize(makeStandardSetup([{ left: 7, right: 0 }], 1)),
        ).toThrow();
        expect(() =>
          engine.initialize({
            turn: 1,
            hands: [
              { pieces: [], count: 20 },
              { pieces: [], count: 20 },
            ],
            boneyard: { pieces: [], count: 0 },
          }),
        ).toThrow();
        // Prior valid state is still intact
        expect(engine.turn).toBe(1);
        expect(engine.handSize(1)).toBe(7);

        // Depth validation (including bestMove(0) which previously hung via negative depth)
        expect(() => engine.bestMove(0)).toThrow("positive integer");
        expect(() => engine.bestMove(-1)).toThrow("positive integer");
        expect(() => engine.bestMove(1.5)).toThrow("positive integer");
        expect(() => engine.bestMove(Number.NaN)).toThrow("positive integer");

        // Piece & count validation
        expect(() =>
          engine.playMove({ piece: { left: -1, right: 0 }, side: "left" }),
        ).toThrow();
        expect(() => engine.perfectPick({ left: 0, right: 7 })).toThrow();
        expect(() => engine.imperfectPick(-1)).toThrow();
        expect(() => engine.imperfectPick(99)).toThrow();
        expect(() => engine.handSize(3)).toThrow();

        // 0-move position throws cleanly in both bestMove and iterativeDeepening
        engine.initialize({
          turn: 0,
          hands: [
            { pieces: [], count: 2 },
            {
              pieces: [{ piece: { left: 0, right: 0 }, presence: "certain" }],
              count: 1,
            },
          ],
          boneyard: { pieces: [], count: 0 },
        });
        engine.playMove({ piece: { left: 6, right: 6 }, side: "left" });
        expect(engine.turn).toBe(1);
        expect(() => engine.bestMove(2)).toThrow("no legal playing moves");
        await expect(engine.iterativeDeepening(() => {})).rejects.toThrow(
          "no legal playing moves",
        );

        // Soak loop: 500 repeated re-initializations + searches + debugPrint must not leak/OOM
        const initialBytes = engine.sharedMemory.byteLength;
        for (let i = 0; i < 500; i++) {
          engine.initialize(makeStandardSetup(SELF_HAND, 1));
          const r = engine.bestMove(1);
          expect(r.status).toBe("success");
          engine.debugPrint();
        }
        expect(engine.sharedMemory.byteLength).toBe(initialBytes);
      } finally {
        engine.dispose();
      }

      // idempotent dispose + post-dispose guard
      engine.dispose();
      expect(() => engine.pass()).toThrow("disposed");
      expect(() => engine.bestMove(1)).toThrow("disposed");
      expect(() => engine.handSize(0)).toThrow("disposed");
    });
  });
}
