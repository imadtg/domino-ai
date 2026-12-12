function assert(condition, message) {
  if (!condition) {
    throw new Error(message || "Assertion failed");
  }
}

function assertEqual(actual, expected, label) {
  if (actual !== expected) {
    throw new Error(
      `${label || "assertEqual"}: expected ${JSON.stringify(expected)}, got ${JSON.stringify(actual)}`,
    );
  }
}

function assertDeepEqual(actual, expected, label) {
  const a = JSON.stringify(actual);
  const b = JSON.stringify(expected);
  if (a !== b) {
    throw new Error(`${label || "assertDeepEqual"}: expected ${b}, got ${a}`);
  }
}

function assertThrows(fn, substring) {
  let threw = false;
  try {
    fn();
  } catch (err) {
    threw = true;
    if (substring) {
      const msg = err instanceof Error ? err.message : String(err);
      if (!msg.includes(substring)) {
        throw new Error(
          `Expected error containing ${JSON.stringify(substring)}, got ${JSON.stringify(msg)}`,
        );
      }
    }
  }
  if (!threw) {
    throw new Error(
      `Expected function to throw${substring ? ` (${substring})` : ""}`,
    );
  }
}

async function assertRejects(fn, substring) {
  let threw = false;
  try {
    await fn();
  } catch (err) {
    threw = true;
    if (substring) {
      const msg = err instanceof Error ? err.message : String(err);
      if (!msg.includes(substring)) {
        throw new Error(
          `Expected rejection containing ${JSON.stringify(substring)}, got ${JSON.stringify(msg)}`,
        );
      }
    }
  }
  if (!threw) {
    throw new Error(
      `Expected promise to reject${substring ? ` (${substring})` : ""}`,
    );
  }
}

function makeStandardSetup(
  selfPieces,
  turn = 1,
  opponentCount = 7,
  knownPlayer = 1,
) {
  const totalPieces = 28;
  const boneyardCount = totalPieces - selfPieces.length - opponentCount;
  const hands = [
    { pieces: [], count: opponentCount },
    { pieces: [], count: opponentCount },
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

function allDominoes() {
  const pieces = [];
  for (let i = 0; i < 7; i++) {
    for (let j = i; j < 7; j++) {
      pieces.push({ left: i, right: j });
    }
  }
  return pieces;
}

const SELF_HAND = [
  { left: 6, right: 6 },
  { left: 6, right: 5 },
  { left: 5, right: 4 },
  { left: 4, right: 3 },
  { left: 3, right: 2 },
  { left: 2, right: 1 },
  { left: 1, right: 0 },
];

const BUNDLES = [
  { name: "prod (dist/engine.mjs)", url: "/dist/engine.mjs" },
  { name: "dev (dist/dev/engine.mjs)", url: "/dist/dev/engine.mjs" },
];

async function runSuiteForBundle(bundle) {
  const results = [];
  async function runCase(name, fn) {
    const t0 = performance.now();
    try {
      await fn();
      results.push({
        bundle: bundle.name,
        name,
        passed: true,
        durationMs: Math.round((performance.now() - t0) * 100) / 100,
      });
    } catch (err) {
      results.push({
        bundle: bundle.name,
        name,
        passed: false,
        error: err instanceof Error ? err.stack || err.message : String(err),
        durationMs: Math.round((performance.now() - t0) * 100) / 100,
      });
    }
  }

  const mod = await import(bundle.url);
  const { createEngine, DominoEngine, default: defaultExport } = mod;

  await runCase(
    "creates engine with SharedArrayBuffer, expected C constants, and default print handling",
    async () => {
      assertEqual(defaultExport, createEngine, "default export");
      const engine = await DominoEngine.create({ print: undefined });
      try {
        assert(engine instanceof DominoEngine, "instanceof DominoEngine");
        assert(
          engine.sharedMemory instanceof SharedArrayBuffer,
          "sharedMemory instanceof SharedArrayBuffer",
        );
        assert(engine.fallbackFlagAddress > 0, "fallbackFlagAddress > 0");
        assertEqual(engine.fallbackFlagAddress % 4, 0, "4-byte alignment");
        assertEqual(engine.numberOfPlayers, 2, "numberOfPlayers");
        assertEqual(engine.pips, 7, "pips");
        assertEqual(engine.selfPlayer, 1, "selfPlayer");
        assertEqual(engine.boneyardIndex, 2, "boneyardIndex");

        const origLog = console.log;
        const captured = [];
        console.log = (...args) => captured.push(args.join(" "));
        try {
          engine.initialize(makeStandardSetup(SELF_HAND, 1));
          engine.debugPrint();
        } finally {
          console.log = origLog;
        }
        assert(
          captured.join("\n").includes("moves"),
          "debugPrint logs moves with default print",
        );
      } finally {
        engine.dispose();
      }
    },
  );

  await runCase(
    "initializes with default selfPlayer, searches bestMove, plays both sides, picks, passes, and detects game over",
    async () => {
      const logs = [];
      const engine = await createEngine({
        print: (...args) => logs.push(args.join(" ")),
      });
      try {
        engine.initialize(makeStandardSetup(SELF_HAND, 1));
        assertEqual(engine.turn, 1, "initial turn");
        assertEqual(engine.isOver, false, "initial isOver");
        assertEqual(engine.handSize(0), 7, "opp hand size");
        assertEqual(engine.handSize(1), 7, "self hand size");
        assertEqual(engine.handSize(engine.boneyardIndex), 14, "boneyard size");

        const res = engine.bestMove(3);
        assertEqual(res.status, "success", "bestMove status");
        assert(Number.isFinite(res.score), "finite score");
        assert(res.numberOfExploredNodes > 0, "nodes > 0");
        assert(
          res.bestMove.side === "left" || res.bestMove.side === "right",
          "valid side",
        );
        const fromHand = SELF_HAND.some(
          (p) =>
            (p.left === res.bestMove.piece.left &&
              p.right === res.bestMove.piece.right) ||
            (p.left === res.bestMove.piece.right &&
              p.right === res.bestMove.piece.left),
        );
        assert(fromHand, "bestMove piece is in self hand");

        engine.playMove(res.bestMove);
        assertEqual(engine.turn, 0, "turn after playMove");
        assertEqual(engine.handSize(1), 6, "self hand size after playMove");

        engine.imperfectPick(2);
        assertEqual(engine.handSize(0), 9, "opp hand size after imperfectPick");
        assertEqual(
          engine.handSize(engine.boneyardIndex),
          12,
          "boneyard size after imperfectPick",
        );

        engine.pass();
        assertEqual(engine.turn, 1, "turn after pass");

        engine.perfectPick({ left: 0, right: 0 });
        assertEqual(engine.handSize(1), 7, "self hand size after perfectPick");
        assertEqual(
          engine.handSize(engine.boneyardIndex),
          11,
          "boneyard size after perfectPick",
        );

        engine.debugPrint();
        const combined = logs.join("\n");
        assert(combined.includes("moves"), "debugPrint output has moves");
        assert(
          combined.includes("pass prob ="),
          "debugPrint output has pass prob",
        );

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
        assertEqual(engine.isOver, false, "not over after opp play");
        engine.playMove({ piece: { left: 6, right: 2 }, side: "right" });
        assertEqual(engine.handSize(1), 0, "self empty hand");
        assertEqual(engine.isOver, true, "game over");
      } finally {
        engine.dispose();
      }
    },
  );

  await runCase(
    "supports knownPlayer = 0, domino-vis possible opponent pieces, and clean re-initialization",
    async () => {
      const engine = await createEngine({ print: () => {} });
      try {
        const remaining = allDominoes().filter(
          (p) =>
            !SELF_HAND.some(
              (s) =>
                (s.left === p.left && s.right === p.right) ||
                (s.left === p.right && s.right === p.left),
            ),
        );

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
        assertEqual(first.status, "success", "knownPlayer=0 bestMove");
        engine.playMove({ piece: { left: 6, right: 6 }, side: "left" });
        assertEqual(engine.turn, 1, "turn after knownPlayer=0 play");

        // Re-init with a fresh single-tile hand; stale [6|6] snake must not leak
        engine.initialize(makeStandardSetup([{ left: 0, right: 0 }], 1, 1));
        assertEqual(engine.turn, 1, "turn after re-init");
        const res = engine.bestMove(2);
        assertEqual(res.status, "success", "bestMove after re-init");
        assertDeepEqual(
          res.bestMove.piece,
          { left: 0, right: 0 },
          "fresh piece playable after re-init",
        );
      } finally {
        engine.dispose();
      }
    },
  );

  await runCase(
    "iterativeDeepening handles finish, cancelSearch(), final-depth cancel race, and cross-thread Web Worker cancellation",
    async () => {
      const engine = await createEngine({ print: () => {} });
      try {
        const endgameSetup = {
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

        const finishedEvents = [];
        await engine.iterativeDeepening((info) => {
          finishedEvents.push(info);
        });
        assert(finishedEvents.length >= 2, "at least 2 events on finish");
        assertEqual(finishedEvents[0]?.status, "ongoing", "first event ongoing");
        assertEqual(
          finishedEvents[finishedEvents.length - 1]?.status,
          "finished",
          "last event finished",
        );

        // Final-depth cancel race: cancelSearch() on final ongoing callback must emit "interrupted"
        const finalDepth = finishedEvents.filter(
          (e) => e.status === "ongoing",
        ).length;
        const raceEvents = [];
        await engine.iterativeDeepening((info) => {
          raceEvents.push(info);
          if (info.status === "ongoing" && info.depth === finalDepth) {
            engine.cancelSearch();
          }
        });
        assertEqual(
          raceEvents[raceEvents.length - 1]?.status,
          "interrupted",
          "final-depth cancel emits interrupted",
        );

        // Mid-loop cancellation via raw SharedArrayBuffer Atomics.store
        engine.initialize(makeStandardSetup(SELF_HAND, 1));
        const cancelEvents = [];
        const flagView = new Int32Array(engine.sharedMemory);
        const flagIndex = engine.fallbackFlagAddress >>> 2;

        await engine.iterativeDeepening((info) => {
          cancelEvents.push(info);
          if (info.status === "ongoing" && info.depth === 2) {
            Atomics.store(flagView, flagIndex, 1);
          }
        });
        assertDeepEqual(
          cancelEvents
            .filter((e) => e.status === "ongoing")
            .map((e) => e.depth),
          [1, 2],
          "cancelled after depth 2",
        );
        assertEqual(
          cancelEvents[cancelEvents.length - 1]?.status,
          "interrupted",
          "mid-loop cancel emits interrupted",
        );

        const recovered = engine.bestMove(2);
        assertEqual(recovered.status, "success", "post-abort recovery");
      } finally {
        engine.dispose();
      }

      // Real browser Web Worker cross-thread mid-search cancellation
      const workerOutcome = await new Promise((resolvePromise, rejectPromise) => {
        const worker = new Worker("/tests/cancel-worker.mjs", {
          type: "module",
        });
        const timeout = setTimeout(() => {
          worker.terminate();
          rejectPromise(new Error("cross-thread worker cancel timed out"));
        }, 15_000);

        worker.onerror = (err) => {
          clearTimeout(timeout);
          worker.terminate();
          rejectPromise(new Error(err.message || "Worker error"));
        };

        worker.onmessage = (event) => {
          const msg = event.data;
          if (msg.type === "searching") {
            const flagView = new Int32Array(msg.sharedMemory);
            const flagIndex = msg.fallbackFlagAddress >>> 2;
            setTimeout(() => {
              Atomics.store(flagView, flagIndex, 1);
            }, 15);
          } else if (msg.type === "done") {
            clearTimeout(timeout);
            worker.terminate();
            resolvePromise(msg);
          } else if (msg.type === "error") {
            clearTimeout(timeout);
            worker.terminate();
            rejectPromise(new Error(msg.error));
          }
        };

        worker.postMessage({
          bundleUrl: bundle.url,
          setup: makeStandardSetup(SELF_HAND, 1),
        });
      });

      assertEqual(
        workerOutcome.finalStatus,
        "interrupted",
        "worker finalStatus",
      );
      assert(
        workerOutcome.maxOngoingDepth >= 3,
        `worker maxOngoingDepth >= 3 (got ${workerOutcome.maxOngoingDepth})`,
      );
      assertEqual(
        workerOutcome.recoveredStatus,
        "success",
        "worker recoveredStatus",
      );
      assert(workerOutcome.recoveredNodes > 0, "worker recoveredNodes > 0");
    },
  );

  await runCase(
    "validates arguments, preserves state on failed initialize(), guards 0-move positions, avoids heap leaks, and enforces dispose",
    async () => {
      const engine = await createEngine({ print: () => {} });
      try {
        engine.initialize(makeStandardSetup(SELF_HAND, 1));
        assertEqual(engine.turn, 1, "initial turn");

        assertThrows(() =>
          engine.initialize({
            turn: 0,
            hands: [{ pieces: [], count: 7 }],
            boneyard: { pieces: [], count: 21 },
          }),
        );
        assertThrows(() => engine.initialize(makeStandardSetup(SELF_HAND, 1), 2));
        assertThrows(() => engine.initialize(makeStandardSetup(SELF_HAND, 5)));
        assertThrows(() =>
          engine.initialize(makeStandardSetup([{ left: 7, right: 0 }], 1)),
        );
        assertThrows(() =>
          engine.initialize({
            turn: 1,
            hands: [
              { pieces: [], count: 20 },
              { pieces: [], count: 20 },
            ],
            boneyard: { pieces: [], count: 0 },
          }),
        );
        // Duplicate certain piece across hands (even flipped [6|5] vs [5|6]) must throw
        assertThrows(
          () =>
            engine.initialize({
              turn: 1,
              hands: [
                {
                  pieces: [{ piece: { left: 5, right: 6 }, presence: "certain" }],
                  count: 1,
                },
                {
                  pieces: [{ piece: { left: 6, right: 5 }, presence: "certain" }],
                  count: 1,
                },
              ],
              boneyard: { pieces: [], count: 0 },
            }),
          "duplicate certain piece",
        );
        // More certain pieces than hand count must throw
        assertThrows(
          () =>
            engine.initialize({
              turn: 1,
              hands: [
                { pieces: [], count: 1 },
                {
                  pieces: [
                    { piece: { left: 0, right: 0 }, presence: "certain" },
                    { piece: { left: 1, right: 1 }, presence: "certain" },
                  ],
                  count: 1,
                },
              ],
              boneyard: { pieces: [], count: 0 },
            }),
          "certain pieces",
        );
        // Prior valid state must be intact after failed initialize()
        assertEqual(engine.turn, 1, "preserved turn");
        assertEqual(engine.handSize(1), 7, "preserved hand size");

        assertThrows(() => engine.bestMove(0), "positive integer");
        assertThrows(() => engine.bestMove(-1), "positive integer");
        assertThrows(() => engine.bestMove(1.5), "positive integer");
        assertThrows(() => engine.bestMove(Number.NaN), "positive integer");

        assertThrows(() =>
          engine.playMove({ piece: { left: -1, right: 0 }, side: "left" }),
        );
        assertThrows(() => engine.perfectPick({ left: 0, right: 7 }));
        assertThrows(() => engine.imperfectPick(0));
        assertThrows(() => engine.imperfectPick(-1));
        assertThrows(() => engine.imperfectPick(99));
        assertThrows(() => engine.handSize(3));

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
        assertEqual(engine.turn, 1, "turn on 0-move position");
        assertThrows(() => engine.bestMove(2), "no legal playing moves");
        await assertRejects(
          () => engine.iterativeDeepening(() => {}),
          "no legal playing moves",
        );

        // 500-iteration soak test verifies zero WASM heap leaks / OOM
        const initialBytes = engine.sharedMemory.byteLength;
        for (let i = 0; i < 500; i++) {
          engine.initialize(makeStandardSetup(SELF_HAND, 1));
          const r = engine.bestMove(1);
          assertEqual(r.status, "success", `soak iteration ${i}`);
          engine.debugPrint();
        }
        assertEqual(
          engine.sharedMemory.byteLength,
          initialBytes,
          "constant sharedMemory size across 500 re-inits",
        );
      } finally {
        engine.dispose();
      }

      // Idempotent dispose + post-dispose guards
      engine.dispose();
      assertThrows(() => engine.pass(), "disposed");
      assertThrows(() => engine.bestMove(1), "disposed");
      assertThrows(() => engine.handSize(0), "disposed");
    },
  );

  return results;
}

async function main() {
  const allResults = [];
  let fatalError = null;
  try {
    assert(
      globalThis.crossOriginIsolated === true,
      "Expected crossOriginIsolated === true for SharedArrayBuffer tests",
    );
    for (const bundle of BUNDLES) {
      const bundleResults = await runSuiteForBundle(bundle);
      allResults.push(...bundleResults);
    }
  } catch (err) {
    fatalError = err instanceof Error ? err.stack || err.message : String(err);
  }

  await fetch("/results", {
    method: "POST",
    headers: { "content-type": "application/json" },
    body: JSON.stringify({ results: allResults, fatalError }),
  });
}

main();
