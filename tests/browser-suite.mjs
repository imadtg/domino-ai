import {
  runInterleavingFuzzer,
  runWorkerInterruptFuzzer,
} from "./fuzz-suite.mjs";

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
      assert(Math.abs(opening.score - 8.236791) < 1e-4, `opening score: ${opening.score}`);
      assertEqual(opening.numberOfExploredNodes, 261, "opening nodes");
      assertEqual(opening.pruned, true, "opening pruned");
      assertEqual(opening.hitHorizon, true, "opening hitHorizon");

      engine.initialize({
        turn: 0,
        hands: [{ count: 7, knownPieces: SELF_HAND }, { count: 7 }],
      });
      const mirrored = engine.bestMove(3);
      assertEqual(mirrored.status, "success", "mirrored opening status");
      assertMove(mirrored.bestMove, opening.bestMove, "mirrored opening move");
      assert(Math.abs(mirrored.score - opening.score) < 1e-4, `mirrored score: ${mirrored.score}`);
      assertEqual(mirrored.numberOfExploredNodes, opening.numberOfExploredNodes, "mirrored nodes");
      assertEqual(mirrored.pruned, opening.pruned, "mirrored pruned");
      assertEqual(mirrored.hitHorizon, opening.hitHorizon, "mirrored hitHorizon");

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
      assertEqual(midgame.numberOfExploredNodes, 120, "midgame nodes");
      assertEqual(midgame.pruned, true, "midgame pruned");
      assertEqual(midgame.hitHorizon, true, "midgame hitHorizon");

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
      assertEqual(exact.pruned, false, "exact pruned");
      assertEqual(exact.hitHorizon, false, "exact hitHorizon");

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
      assertEqual(blocked.pruned, false, "blocked pruned");
      assertEqual(blocked.hitHorizon, false, "blocked hitHorizon");
    } finally {
      engine.dispose();
    }
  });

  await runCase("horizon-triggered pruning & exact refinement (pruned -> unpruned -> finished)", async () => {
    const engine = await createEngine();
    try {
      const chain = [
        { t: 1, p: [6, 6] },
        { t: 0, p: [6, 0] },
        { t: 1, p: [0, 0] },
        { t: 0, p: [0, 1] },
        { t: 1, p: [1, 1] },
        { t: 0, p: [1, 3] },
        { t: 1, p: [3, 3] },
        { t: 0, p: [3, 5] },
        { t: 1, p: [5, 5] },
        { t: 0, p: [5, 2] },
        { t: 1, p: [2, 2] },
        { t: 0, p: [2, 4] },
        { t: 1, p: [4, 4] },
        { t: 0, p: [4, 6] },
        { t: 1, p: [6, 5] },
        { t: 0, p: [5, 1] },
        { t: 1, p: [1, 2] },
        { t: 0, p: [2, 0] },
        { t: 1, p: [0, 3] },
        { t: 0, p: [3, 4] },
      ];
      const selfKnown = [
        ...chain
          .filter((m) => m.t === 1)
          .map((m) => ({ left: m.p[0], right: m.p[1] })),
        { left: 3, right: 2 },
        { left: 4, right: 0 },
      ];

      engine.initialize({
        turn: 1,
        hands: [
          { count: 13 },
          { count: 12, knownPieces: selfKnown },
        ],
        boneyard: { count: 3 },
      });
      for (let i = 0; i < chain.length; i++) {
        const [left, right] = chain[i].p;
        engine.playMove({ piece: { left, right }, side: i === 0 ? "left" : "right" });
      }

      const steps = [];
      let terminalStatus = null;
      await engine.iterativeDeepening((progress) => {
        if (progress.status === "ongoing") {
          steps.push({ depth: progress.depth, ...progress.searchResult });
        } else {
          terminalStatus = progress.status;
        }
      });

      assertEqual(terminalStatus, "finished", "ID terminal status");
      assert(steps.length >= 2, `expected multi-depth ID (got ${steps.length})`);

      const prunedNoHorizonIdx = steps.findIndex((s) => s.pruned && !s.hitHorizon);
      assert(
        prunedNoHorizonIdx > 0,
        "expected a pruned full-depth pass (pruned=true, hitHorizon=false) before refinement",
      );
      assert(
        steps.slice(0, prunedNoHorizonIdx).every((s) => s.hitHorizon),
        "all depths before pruned full-depth pass should hit horizon",
      );

      const finalStep = steps[steps.length - 1];
      assertEqual(prunedNoHorizonIdx, steps.length - 2, "exact refinement immediately follows pruned full-depth pass");
      assertEqual(finalStep.pruned, false, "final ID pass pruned");
      assertEqual(finalStep.hitHorizon, false, "final ID pass hitHorizon");

      const exact = engine.bestMove(Infinity);
      assertEqual(exact.status, "success", "bestMove(Infinity) status");
      assertEqual(exact.pruned, false, "bestMove(Infinity) pruned");
      assertEqual(exact.hitHorizon, false, "bestMove(Infinity) hitHorizon");
      assertMove(finalStep.bestMove, exact.bestMove, "final ID move matches bestMove(Infinity)");
      assert(
        Math.abs(finalStep.score - exact.score) < 1e-5,
        `final ID score ${finalStep.score} matches exact ${exact.score}`,
      );
      assertEqual(
        finalStep.numberOfExploredNodes,
        exact.numberOfExploredNodes,
        "final ID nodes match bestMove(Infinity)",
      );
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

  await runCase("seeded interleaving & oracle-equivalence fuzzer", async () => {
    await runInterleavingFuzzer({
      createEngine,
      seed: 0xd0b1405e,
      trials: 30,
      stepsPerTrial: 40,
    });
  });

  await runCase("cross-thread Web Worker jittered-interrupt fuzzer (18 interrupts)", async () => {
    await runWorkerInterruptFuzzer({
      createEngine,
      bundleUrl: bundle.url,
      seed: 0x51a7beef,
      iterations: 18,
    });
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
