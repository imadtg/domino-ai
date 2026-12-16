import { runWasmFuzzSuite } from "./fuzz-suite.mjs";

function assert(cond, msg) {
  if (!cond) throw new Error(msg || "Assertion failed");
}

function assertEqual(actual, expected, label) {
  if (actual !== expected) {
    throw new Error(
      `${label}: expected ${JSON.stringify(expected)}, got ${JSON.stringify(actual)}`,
    );
  }
}

function assertMove(actual, expected, label) {
  if (
    actual.side !== expected.side ||
    actual.piece.left !== expected.piece.left ||
    actual.piece.right !== expected.piece.right
  ) {
    throw new Error(
      `${label}: expected ${expected.side} [${expected.piece.left}|${expected.piece.right}], got ${actual.side} [${actual.piece.left}|${actual.piece.right}]`,
    );
  }
}

function deferred() {
  let resolve;
  const promise = new Promise((r) => {
    resolve = r;
  });
  return { promise, resolve };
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
  { name: "prod (dist/engine.js)", url: "/dist/engine.js" },
  { name: "dev (dist/dev/engine.js)", url: "/dist/dev/engine.js" },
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

  const { createEngine } = await import(bundle.url);

  await runCase("full-game E2E lifecycle (moves, picks, pass, game over, re-init, dispose)", async () => {
    const engine = await createEngine();
    try {
      assert(engine.cancelFlag instanceof Int32Array, "cancelFlag is Int32Array");
      assertEqual(engine.cancelFlag.length, 1, "cancelFlag length");
      assert(engine.cancelFlag.buffer instanceof SharedArrayBuffer, "SharedArrayBuffer");

      engine.initialize({
        turn: 1,
        hands: [{ count: 7 }, { count: 7, knownPieces: SELF_HAND }],
      });
      assertEqual(engine.boneyardSize, 14, "default boneyard");

      const first = engine.bestMove(3);
      assertEqual(first.status, "success", "opening bestMove");
      engine.playMove(first.bestMove);
      assertEqual(engine.turn, 0, "turn switched to opp");
      assertEqual(engine.handSize(1), 6, "self hand decremented");

      engine.imperfectPick(0);
      assertEqual(engine.handSize(0), 7, "opp hand unchanged after imperfectPick(0)");
      engine.imperfectPick(2);
      assertEqual(engine.handSize(0), 9, "opp hand after imperfectPick");
      assertEqual(engine.boneyardSize, 12, "boneyard after imperfectPick");
      engine.pass();
      assertEqual(engine.turn, 1, "turn switched back to self");

      engine.perfectPick({ left: 0, right: 0 });
      assertEqual(engine.handSize(1), 7, "self hand after perfectPick");
      assertEqual(engine.boneyardSize, 11, "boneyard after perfectPick");

      // Re-init cleanly with absentPieces into a 1-tile finish playing on the right side
      engine.initialize({
        turn: 0,
        hands: [
          { count: 2, absentPieces: [{ left: 0, right: 0 }] },
          { count: 1, knownPieces: [{ left: 6, right: 2 }] },
        ],
        boneyard: { count: 0 },
      });
      engine.playMove({ piece: { left: 5, right: 6 }, side: "left" });
      assertEqual(engine.isOver, false, "not over yet");
      engine.playMove({ piece: { left: 6, right: 2 }, side: "right" });
      assertEqual(engine.isOver, true, "game over");

      // Mid-search board mutation during await onProgress must abort cleanly via stateVersion
      engine.initialize({
        turn: 1,
        hands: [{ count: 7 }, { count: 7, knownPieces: SELF_HAND }],
      });
      const idStatuses = [];
      await engine.iterativeDeepening(async (info) => {
        idStatuses.push(info.status);
        if (info.status === "ongoing" && info.depth === 1) {
          engine.playMove(info.searchResult.bestMove);
        }
      });
      assertEqual(idStatuses.join(","), "ongoing,interrupted", "stateVersion interrupts mid-search mutation");
    } finally {
      engine.dispose();
    }
  });

  await runCase("golden position snapshots (opening, mid-game pick, exact domino-out & blocked endgames)", async () => {
    const engine = await createEngine();
    try {
      // 1. Opening 7/7 hand at depth 3 (+ verify 0 <-> 1 player symmetry)
      engine.initialize({
        turn: 1,
        hands: [{ count: 7 }, { count: 7, knownPieces: SELF_HAND }],
      });
      const opening = engine.bestMove(3);
      assertEqual(opening.status, "success", "opening status");
      assertMove(opening.bestMove, { piece: { left: 6, right: 6 }, side: "left" }, "opening move");
      assert(Math.abs(opening.score - 8.269225) < 1e-4, `opening score: ${opening.score}`);
      assertEqual(opening.numberOfExploredNodes, 244, "opening nodes");

      engine.initialize({
        turn: 0,
        hands: [{ count: 7, knownPieces: SELF_HAND }, { count: 7 }],
      });
      const mirrored = engine.bestMove(3);
      assertEqual(mirrored.status, "success", "mirrored opening status");
      assertMove(mirrored.bestMove, opening.bestMove, "mirrored opening move");
      assert(Math.abs(mirrored.score - opening.score) < 1e-4, `mirrored score: ${mirrored.score}`);
      assertEqual(mirrored.numberOfExploredNodes, opening.numberOfExploredNodes, "mirrored nodes");

      // 2. Mid-game position with active boneyard at depth 3 (plays on right)
      engine.initialize({
        turn: 0,
        hands: [
          { count: 6 },
          {
            count: 5,
            knownPieces: [
              { left: 5, right: 5 },
              { left: 5, right: 2 },
              { left: 4, right: 1 },
              { left: 3, right: 0 },
              { left: 2, right: 0 },
            ],
          },
        ],
        boneyard: { count: 15 },
      });
      engine.playMove({ piece: { left: 6, right: 5 }, side: "left" });
      const midgame = engine.bestMove(3);
      assertEqual(midgame.status, "success", "midgame status");
      assertMove(midgame.bestMove, { piece: { left: 5, right: 5 }, side: "right" }, "midgame move");
      assert(Math.abs(midgame.score - 10.944615) < 1e-4, `midgame score: ${midgame.score}`);
      assertEqual(midgame.numberOfExploredNodes, 56, "midgame nodes");

      // 3. Exact full-tree domino-out endgame via bestMove(Infinity)
      engine.initialize({
        turn: 1,
        hands: [
          { count: 1, knownPieces: [{ left: 6, right: 3 }] },
          { count: 2, knownPieces: [{ left: 3, right: 1 }, { left: 1, right: 0 }] },
        ],
        boneyard: { count: 0 },
      });
      const exact = engine.bestMove(Infinity);
      assertEqual(exact.status, "success", "exact status");
      assertMove(exact.bestMove, { piece: { left: 1, right: 0 }, side: "left" }, "exact move");
      assertEqual(exact.score, 9, "exact score");
      assertEqual(exact.numberOfExploredNodes, 5, "exact nodes");

      // 4. Exact full-tree blocked/locked perfect-info endgame via bestMove(Infinity)
      // Playing [5|2] locks out opp's [6|6] for a blocked win (+20); [6|1] or [1|0] lets opp dump [6|6] (+8)
      engine.initialize({
        turn: 1,
        hands: [
          { count: 2, knownPieces: [{ left: 6, right: 6 }, { left: 4, right: 4 }] },
          { count: 3, knownPieces: [{ left: 6, right: 1 }, { left: 1, right: 0 }, { left: 5, right: 2 }] },
        ],
        boneyard: { count: 0 },
      });
      const blocked = engine.bestMove(Infinity);
      assertEqual(blocked.status, "success", "blocked status");
      assertMove(blocked.bestMove, { piece: { left: 5, right: 2 }, side: "left" }, "blocked move");
      assertEqual(blocked.score, 20, "blocked score");
      assertEqual(blocked.numberOfExploredNodes, 14, "blocked nodes");
    } finally {
      engine.dispose();
    }
  });

  await runCase("cross-thread Web Worker iterativeDeepening cancel + recovery", async () => {
    const outcome = await new Promise((resolvePromise, rejectPromise) => {
      const worker = new Worker("/tests/cancel-worker.mjs", { type: "module" });
      const timeout = setTimeout(() => {
        worker.terminate();
        rejectPromise(new Error("worker cancel timed out"));
      }, 15_000);

      worker.onerror = (err) => {
        clearTimeout(timeout);
        worker.terminate();
        rejectPromise(new Error(err.message || "Worker error"));
      };

      worker.onmessage = (event) => {
        const msg = event.data;
        if (msg.type === "searching") {
          setTimeout(() => Atomics.store(msg.cancelFlag, 0, 1), 15);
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
        setup: { turn: 1, hands: [{ count: 7 }, { count: 7, knownPieces: SELF_HAND }] },
      });
    });

    assertEqual(outcome.finalStatus, "interrupted", "worker finalStatus");
    assert(outcome.maxOngoingDepth >= 3, `worker depth >= 3 (got ${outcome.maxOngoingDepth})`);
    assertEqual(outcome.recoveredStatus, "success", "post-abort recovery");
    assert(outcome.recoveredNodes > 0, "post-abort nodes > 0");
  });

  await runCase("reused options object keeps independent engine instances isolated", async () => {
    const sharedOptions = { print: () => {} };
    const e1 = await createEngine(sharedOptions);
    const e2 = await createEngine(sharedOptions);
    try {
      assert(
        e1.cancelFlag.buffer !== e2.cancelFlag.buffer,
        "engines created with shared options must have distinct SharedArrayBuffers",
      );
      e1.initialize({
        turn: 1,
        hands: [{ count: 7 }, { count: 7, knownPieces: SELF_HAND }],
      });
      e2.initialize({
        turn: 1,
        hands: [
          { count: 1, knownPieces: [{ left: 6, right: 3 }] },
          { count: 2, knownPieces: [{ left: 3, right: 1 }, { left: 1, right: 0 }] },
        ],
        boneyard: { count: 0 },
      });

      e1.cancelSearch();
      assertEqual(Atomics.load(e1.cancelFlag, 0), 1, "e1 cancelFlag set");
      assertEqual(Atomics.load(e2.cancelFlag, 0), 0, "e2 cancelFlag unaffected");

      e1.dispose();
      const r2 = e2.bestMove(Infinity);
      assertEqual(r2.status, "success", "e2 unaffected by e1.dispose()");
      assertMove(r2.bestMove, { piece: { left: 1, right: 0 }, side: "left" }, "e2 exact move");
    } finally {
      e1.dispose();
      e2.dispose();
    }
  });

  await runCase("overlapping paused iterativeDeepening + cancel-flag supersession ordering", async () => {
    const engine = await createEngine();
    try {
      const openingSetup = {
        turn: 1,
        hands: [{ count: 7 }, { count: 7, knownPieces: SELF_HAND }],
      };

      // 1. Superseded search A resumes before B after cancelSearch() targets B:
      //    A must exit via searchVersion WITHOUT consuming B's cancelFlag, so B still interrupts.
      engine.initialize(openingSetup);
      const gateA = deferred();
      const gateB = deferred();
      const aPaused = deferred();
      const bPaused = deferred();
      const eventsA = [];
      const eventsB = [];

      const searchA = engine.iterativeDeepening(async (info) => {
        eventsA.push(info.status);
        if (info.status === "ongoing" && info.depth === 1) {
          aPaused.resolve();
          await gateA.promise;
        }
      });
      await aPaused.promise;

      const searchB = engine.iterativeDeepening(async (info) => {
        eventsB.push(info.status);
        if (info.status === "ongoing" && info.depth === 1) {
          bPaused.resolve();
          await gateB.promise;
        }
      });
      await bPaused.promise;

      engine.cancelSearch();
      gateA.resolve();
      await searchA;
      assertEqual(eventsA.join(","), "ongoing,interrupted", "superseded A interrupts");
      assertEqual(
        Atomics.load(engine.cancelFlag, 0),
        1,
        "superseded A must NOT consume B's cancelFlag",
      );

      gateB.resolve();
      await searchB;
      assertEqual(eventsB.join(","), "ongoing,interrupted", "active B sees cancelFlag and interrupts");
      assertEqual(Atomics.load(engine.cancelFlag, 0), 0, "active B clears cancelFlag");

      // 2. Competing bestMove() supersedes a paused iterativeDeepening
      engine.initialize(openingSetup);
      const bmGate = deferred();
      const bmPaused = deferred();
      const bmEvents = [];
      const bmSearch = engine.iterativeDeepening(async (info) => {
        bmEvents.push(info.status);
        if (info.status === "ongoing" && info.depth === 1) {
          bmPaused.resolve();
          await bmGate.promise;
        }
      });
      await bmPaused.promise;
      const single = engine.bestMove(1);
      assertEqual(single.status, "success", "competing bestMove succeeds");
      bmGate.resolve();
      await bmSearch;
      assertEqual(bmEvents.join(","), "ongoing,interrupted", "bestMove supersedes paused ID");

      // 3. Each state mutator (pass, perfectPick, imperfectPick, initialize, dispose) interrupts paused ID
      const mutators = [
        {
          name: "initialize",
          setup: openingSetup,
          mutate: () => engine.initialize(openingSetup),
        },
        {
          name: "perfectPick",
          setup: openingSetup,
          mutate: () => engine.perfectPick({ left: 0, right: 0 }),
        },
        {
          name: "imperfectPick",
          setup: openingSetup,
          pre: () => engine.playMove({ piece: { left: 6, right: 6 }, side: "left" }),
          mutate: () => engine.imperfectPick(1),
        },
        {
          name: "pass",
          setup: openingSetup,
          pre: () => engine.playMove({ piece: { left: 6, right: 6 }, side: "left" }),
          mutate: () => engine.pass(),
        },
      ];

      for (const m of mutators) {
        engine.initialize(m.setup);
        if (m.pre) m.pre();
        const statuses = [];
        await engine.iterativeDeepening(async (info) => {
          statuses.push(info.status);
          if (info.status === "ongoing" && info.depth === 1) {
            m.mutate();
          }
        });
        assertEqual(
          statuses.join(","),
          "ongoing,interrupted",
          `stateVersion interrupts paused ID on ${m.name}`,
        );
      }

      // 4. dispose() during paused onProgress must interrupt cleanly without touching freed gamePtr
      engine.initialize(openingSetup);
      const disposeStatuses = [];
      await engine.iterativeDeepening(async (info) => {
        disposeStatuses.push(info.status);
        if (info.status === "ongoing" && info.depth === 1) {
          engine.dispose();
        }
      });
      assertEqual(
        disposeStatuses.join(","),
        "ongoing,interrupted",
        "stateVersion interrupts paused ID on dispose()",
      );
    } finally {
      engine.dispose();
    }
  });

  await runCase("seeded property-based WASM self-play & mid-search fuzz suite (25 games)", async () => {
    await runWasmFuzzSuite({ createEngine, seed: 0xd0b1405e, games: 25 });
  });

  return results;
}

async function main() {
  const results = [];
  let fatalError = null;
  try {
    assert(globalThis.crossOriginIsolated === true, "Expected crossOriginIsolated === true");
    for (const bundle of BUNDLES) {
      results.push(...(await runSuiteForBundle(bundle)));
    }
  } catch (err) {
    fatalError = err instanceof Error ? err.stack || err.message : String(err);
  }
  await fetch("/results", {
    method: "POST",
    headers: { "content-type": "application/json" },
    body: JSON.stringify({ results, fatalError }),
  });
}

main();
