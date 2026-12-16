import assert from "node:assert/strict";
import { Worker } from "node:worker_threads";

const OPENING_SETUP = {
  turn: 0,
  hands: [
    {
      count: 7,
      knownPieces: [
        { left: 6, right: 6 },
        { left: 6, right: 5 },
        { left: 5, right: 4 },
        { left: 4, right: 3 },
        { left: 3, right: 2 },
        { left: 2, right: 1 },
        { left: 1, right: 0 },
      ],
    },
    { count: 7 },
  ],
};

async function testSpecifier(specifier) {
  const { default: createEngine, createEngine: namedCreateEngine } =
    await import(specifier);
  assert.equal(createEngine, namedCreateEngine);

  const engine = await createEngine({ print: () => {} });
  try {
    assert.equal(engine.numberOfPlayers, 2);
    assert.equal(engine.pips, 7);
    assert.ok(engine.cancelFlag instanceof Int32Array);
    assert.ok(engine.cancelFlag.buffer instanceof SharedArrayBuffer);

    engine.initialize(OPENING_SETUP);
    assert.equal(engine.turn, 0);
    assert.equal(engine.handSize(0), 7);
    assert.equal(engine.handSize(1), 7);
    assert.equal(engine.boneyardSize, 14);
    assert.equal(engine.isOver, false);

    const res = engine.bestMove(2);
    assert.equal(res.status, "success");
    assert.ok(res.numberOfExploredNodes > 0);

    engine.playMove(res.bestMove);
    assert.equal(engine.turn, 1);
    assert.equal(engine.handSize(0), 6);
  } finally {
    engine.dispose();
  }

  // Real cross-thread cancellation in node:worker_threads
  const workerResult = await new Promise((resolve, reject) => {
    const worker = new Worker(
      new URL("./node-cancel-worker.mjs", import.meta.url),
      {
        workerData: { specifier, setup: OPENING_SETUP },
      },
    );
    worker.on("message", (msg) => {
      if (msg.type === "searching") {
        setTimeout(() => {
          Atomics.store(msg.cancelFlag, 0, 1);
        }, 5);
      } else if (msg.type === "done") {
        resolve(msg);
      }
    });
    worker.on("error", reject);
    worker.on("exit", (code) => {
      if (code !== 0) {
        reject(new Error(`Worker exited with code ${code}`));
      }
    });
  });

  assert.equal(workerResult.finalStatus, "interrupted");
  assert.ok(workerResult.maxDepth >= 3);
  assert.equal(workerResult.cancelFlagAfter, 0);
  assert.equal(workerResult.recoveredStatus, "success");
  assert.ok(workerResult.recoveredNodes > 0);

  return workerResult;
}

await testSpecifier("domino-ai");
await testSpecifier("domino-ai/debug");
