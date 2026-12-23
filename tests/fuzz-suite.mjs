function createRng(seed) {
  let state = seed >>> 0;
  return {
    nextUint() {
      state = (state + 0x6d2b79f5) >>> 0;
      let t = state;
      t = Math.imul(t ^ (t >>> 15), t | 1);
      t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
      return (t ^ (t >>> 14)) >>> 0;
    },
    int(bound) {
      return this.nextUint() % bound;
    },
  };
}

function deferred() {
  let resolve;
  const promise = new Promise((r) => {
    resolve = r;
  });
  return { promise, resolve };
}

async function flushMicrotasks() {
  await Promise.resolve();
  await Promise.resolve();
}

function pieceKey(l, r) {
  return l >= r ? `${l}|${r}` : `${r}|${l}`;
}

function piecePlayable(truth, piece) {
  if (truth.snakeEmpty) return true;
  return (
    piece.left === truth.snakeLeft ||
    piece.right === truth.snakeLeft ||
    piece.left === truth.snakeRight ||
    piece.right === truth.snakeRight
  );
}

function truthIsOver(truth) {
  return truth.passCounter === 2 || truth.counts[0] === 0 || truth.counts[1] === 0;
}

function activeHasPlayable(truth) {
  for (const [key, owner] of truth.owners.entries()) {
    if (owner === truth.turn) {
      const [l, r] = key.split("|").map(Number);
      if (piecePlayable(truth, { left: l, right: r })) return true;
    }
  }
  return false;
}

function sameSearchResult(a, b) {
  if (a.status !== b.status) return false;
  if (a.status !== "success") return true;
  return (
    a.bestMove.side === b.bestMove.side &&
    a.bestMove.piece.left === b.bestMove.piece.left &&
    a.bestMove.piece.right === b.bestMove.piece.right &&
    Math.abs(a.score - b.score) < 1e-4 &&
    a.numberOfExploredNodes === b.numberOfExploredNodes
  );
}

function formatResult(r) {
  if (r.status !== "success") return r.status;
  return `${r.bestMove.side} [${r.bestMove.piece.left}|${r.bestMove.piece.right}] score=${r.score.toFixed(4)} nodes=${r.numberOfExploredNodes}`;
}

function dealSmallGame(rng) {
  const deck = [];
  for (let i = 0; i < 7; i++) {
    for (let j = 0; j <= i; j++) {
      deck.push({ left: i, right: j });
    }
  }
  for (let i = deck.length - 1; i > 0; i--) {
    const j = rng.int(i + 1);
    [deck[i], deck[j]] = [deck[j], deck[i]];
  }

  // Keep hands small enough that full iterativeDeepening finishes quickly even if a bug prevents interruption
  const h0 = 2 + rng.int(3); // 2..4
  const h1 = 2 + rng.int(3); // 2..4
  const by = rng.int(4); // 0..3
  const p0 = deck.slice(0, h0);
  const p1 = deck.slice(h0, h0 + h1);
  const byStack = deck.slice(h0 + h1, h0 + h1 + by);

  const owners = new Map();
  for (const p of p0) owners.set(pieceKey(p.left, p.right), 0);
  for (const p of p1) owners.set(pieceKey(p.left, p.right), 1);
  for (const p of byStack) owners.set(pieceKey(p.left, p.right), 2);

  const turn = rng.int(2);
  const setup = {
    turn,
    hands: [
      { count: h0, knownPieces: p0 },
      { count: h1, knownPieces: p1 },
    ],
    boneyard: { count: by },
  };
  const truth = {
    owners,
    counts: [h0, h1, by],
    byStack,
    snakeEmpty: true,
    snakeLeft: -1,
    snakeRight: -1,
    turn,
    passCounter: 0,
  };
  return { setup, truth };
}

function applyTruthPlay(truth, move) {
  truth.owners.set(pieceKey(move.piece.left, move.piece.right), -1);
  truth.counts[truth.turn]--;
  if (truth.snakeEmpty) {
    truth.snakeEmpty = false;
    truth.snakeLeft = move.piece.left;
    truth.snakeRight = move.piece.right;
  } else if (move.side === "left") {
    truth.snakeLeft = move.piece.left;
  } else {
    truth.snakeRight = move.piece.right;
  }
  truth.turn = 1 - truth.turn;
  truth.passCounter = 0;
}

/**
 * Seeded interleaving & oracle-equivalence fuzzer.
 * Randomly schedules consumer operations (start iterativeDeepening, resume any paused
 * onProgress callback out-of-order, bestMove, cancelSearch, and valid board mutations)
 * against `dut`, checking universal invariants and exact trajectory equivalence against
 * an uninterrupted `oracle` engine fed only the board mutations.
 */
export async function runInterleavingFuzzer({
  createEngine,
  seed = 0xd0b1405e,
  trials = 30,
  stepsPerTrial = 40,
}) {
  const rng = createRng(seed);
  const dut = await createEngine();
  const oracle = await createEngine();

  try {
    for (let trial = 0; trial < trials; trial++) {
      let { setup, truth } = dealSmallGame(rng);
      dut.initialize(setup);
      oracle.initialize(setup);

      const dutTrace = [];
      const oracleTrace = [];
      const record = (msg, alsoOracle = false) => {
        dutTrace.push(`#${String(dutTrace.length).padStart(2, "0")} ${msg}`);
        if (alsoOracle) {
          oracleTrace.push(`#${String(oracleTrace.length).padStart(2, "0")} ${msg}`);
        }
      };
      record(`initialize(turn=${setup.turn}, h0=${truth.counts[0]}, h1=${truth.counts[1]}, by=${truth.counts[2]})`, true);

      const fail = (reason) => {
        throw new Error(
          `Interleaving fuzzer failure (seed=0x${seed.toString(16)} trial=${trial}): ${reason}\n` +
            `--- DUT trace ---\n${dutTrace.join("\n")}\n` +
            `--- Oracle trace ---\n${oracleTrace.join("\n")}`,
        );
      };

      let boardVersion = 0;
      let latestSearchId = 0;
      let pendingCancel = null; // { searchId, atDepth }
      let paused = [];
      const allRuns = [];
      let oracleCache = new Map();

      const oracleBestMove = (depth) => {
        const key = `${boardVersion}:${depth}`;
        if (!oracleCache.has(key)) {
          oracleCache.set(key, oracle.bestMove(depth));
        }
        return oracleCache.get(key);
      };

      const assertEngineMatchesOracle = (label) => {
        if (
          dut.turn !== oracle.turn ||
          dut.handSize(0) !== oracle.handSize(0) ||
          dut.handSize(1) !== oracle.handSize(1) ||
          dut.boneyardSize !== oracle.boneyardSize ||
          dut.isOver !== oracle.isOver
        ) {
          fail(
            `${label}: state diverged from oracle ` +
              `(dut: turn=${dut.turn} h=${dut.handSize(0)}/${dut.handSize(1)} by=${dut.boneyardSize} over=${dut.isOver}; ` +
              `oracle: turn=${oracle.turn} h=${oracle.handSize(0)}/${oracle.handSize(1)} by=${oracle.boneyardSize} over=${oracle.isOver})`,
          );
        }
      };

      const startIdSearch = async () => {
        const searchId = ++latestSearchId;
        const startBoard = boardVersion;
        pendingCancel = null;
        const run = {
          searchId,
          startBoard,
          lastDepth: 0,
          terminal: null,
          pausedGate: null,
        };
        record(`start ID#${searchId} (boardV=${startBoard})`);

        const promise = dut
          .iterativeDeepening(async (info) => {
            if (run.terminal !== null) {
              fail(`ID#${searchId} emitted "${info.status}" after already terminating with "${run.terminal}"`);
            }
            if (info.status === "ongoing") {
              if (boardVersion !== run.startBoard) {
                fail(
                  `ID#${searchId} emitted ongoing depth=${info.depth} after board mutated ` +
                    `(started at boardV=${run.startBoard}, now boardV=${boardVersion})`,
                );
              }
              if (latestSearchId !== run.searchId) {
                fail(
                  `ID#${searchId} emitted ongoing depth=${info.depth} after newer search #${latestSearchId} started`,
                );
              }
              if (
                pendingCancel &&
                pendingCancel.searchId === run.searchId &&
                info.depth > pendingCancel.atDepth
              ) {
                fail(
                  `ID#${searchId} advanced to depth=${info.depth} despite pending cancelSearch() at depth=${pendingCancel.atDepth}`,
                );
              }
              run.lastDepth = info.depth;
              run.lastResult = info.searchResult;
              const gate = deferred();
              run.pausedGate = gate;
              paused.push(run);
              await gate.promise;
              run.pausedGate = null;
              return;
            }

            if (info.status === "finished") {
              if (boardVersion !== run.startBoard) {
                fail(
                  `ID#${searchId} emitted "finished" after board mutated ` +
                    `(started at boardV=${run.startBoard}, now boardV=${boardVersion})`,
                );
              }
              if (latestSearchId !== run.searchId) {
                fail(
                  `ID#${searchId} emitted "finished" after newer search #${latestSearchId} started`,
                );
              }
              if (pendingCancel && pendingCancel.searchId === run.searchId) {
                fail(
                  `ID#${searchId} emitted "finished" despite pending cancelSearch() at depth=${pendingCancel.atDepth}`,
                );
              }
              // Verify Best-First exact completion matches oracle's exact full-tree search
              const exactOracle = oracleBestMove(Number.POSITIVE_INFINITY);
              if (
                !run.lastResult ||
                exactOracle.status !== "success" ||
                Math.abs(run.lastResult.score - exactOracle.score) > 1e-4
              ) {
                fail(
                  `ID#${searchId} finished score diverged from exact oracle:\n` +
                    `  DUT:    ${run.lastResult ? formatResult(run.lastResult) : "none"}\n` +
                    `  Oracle: ${formatResult(exactOracle)}`,
                );
              }
              run.terminal = "finished";
              record(`ID#${searchId} -> finished (maxDepth=${run.lastDepth})`);
              return;
            }

            if (info.status === "interrupted") {
              run.terminal = "interrupted";
              if (pendingCancel && pendingCancel.searchId === run.searchId) {
                pendingCancel = null;
              }
              record(`ID#${searchId} -> interrupted (lastDepth=${run.lastDepth})`);
            }
          })
          .catch((err) => {
            if (err instanceof Error && err.message.startsWith("Interleaving fuzzer failure")) {
              throw err;
            }
            fail(`ID#${searchId} threw unexpectedly: ${err instanceof Error ? err.message : String(err)}`);
          });

        allRuns.push({ run, promise });
        // Yield once so ID#searchId completes depth 1 and pauses in onProgress
        await flushMicrotasks();
      };

      const resumeRandomPaused = async () => {
        const idx = rng.int(paused.length);
        const [run] = paused.splice(idx, 1);
        record(`resume ID#${run.searchId} (at depth=${run.lastDepth})`);
        run.pausedGate.resolve();
        await flushMicrotasks();
      };

      const applyBoardMutation = () => {
        if (truthIsOver(truth) || rng.int(12) === 0) {
          ({ setup, truth } = dealSmallGame(rng));
          dut.initialize(setup);
          oracle.initialize(setup);
          boardVersion++;
          oracleCache = new Map();
          pendingCancel = null;
          record(
            `initialize(turn=${setup.turn}, h0=${truth.counts[0]}, h1=${truth.counts[1]}, by=${truth.counts[2]})`,
            true,
          );
          assertEngineMatchesOracle("after initialize");
          return;
        }

        if (!activeHasPlayable(truth)) {
          if (truth.counts[2] > 0) {
            const anyPlayableInBoneyard = truth.byStack.some((p) =>
              piecePlayable(truth, p),
            );
            if (!anyPlayableInBoneyard && rng.int(2) === 0) {
              const count = truth.counts[2];
              while (truth.byStack.length > 0) {
                const drawn = truth.byStack.pop();
                truth.owners.set(pieceKey(drawn.left, drawn.right), truth.turn);
                truth.counts[truth.turn]++;
                truth.counts[2]--;
              }
              dut.imperfectPick(count);
              oracle.imperfectPick(count);
              record(`imperfectPick(${count})`, true);
            } else {
              const drawn = truth.byStack.pop();
              truth.owners.set(pieceKey(drawn.left, drawn.right), truth.turn);
              truth.counts[truth.turn]++;
              truth.counts[2]--;
              dut.perfectPick(drawn);
              oracle.perfectPick(drawn);
              record(`perfectPick([${drawn.left}|${drawn.right}])`, true);
            }
          } else {
            truth.turn = 1 - truth.turn;
            truth.passCounter++;
            dut.pass();
            oracle.pass();
            record(`pass()`, true);
          }
          boardVersion++;
          oracleCache = new Map();
          pendingCancel = null;
          assertEngineMatchesOracle("after pick/pass");
          return;
        }

        const oracleMove = oracleBestMove(1);
        applyTruthPlay(truth, oracleMove.bestMove);
        dut.playMove(oracleMove.bestMove);
        oracle.playMove(oracleMove.bestMove);
        boardVersion++;
        oracleCache = new Map();
        pendingCancel = null;
        record(
          `playMove(${oracleMove.bestMove.side} [${oracleMove.bestMove.piece.left}|${oracleMove.bestMove.piece.right}])`,
          true,
        );
        assertEngineMatchesOracle("after playMove");
      };

      for (let step = 0; step < stepsPerTrial; step++) {
        const canSearch = !truthIsOver(truth) && activeHasPlayable(truth);
        const actions = ["mutate"];
        if (canSearch && paused.length < 3) {
          actions.push("start_id", "start_id", "best_move");
        }
        if (paused.length > 0) {
          actions.push("resume", "resume", "cancel");
        }

        const choice = actions[rng.int(actions.length)];
        if (choice === "start_id") {
          await startIdSearch();
        } else if (choice === "resume") {
          await resumeRandomPaused();
        } else if (choice === "cancel") {
          const activePaused = paused.find((r) => r.searchId === latestSearchId);
          dut.cancelSearch();
          if (activePaused && !pendingCancel) {
            pendingCancel = {
              searchId: activePaused.searchId,
              atDepth: activePaused.lastDepth,
            };
          }
          record(`cancelSearch() (latest=ID#${latestSearchId})`);
        } else if (choice === "best_move") {
          const depth = 1 + rng.int(2);
          latestSearchId++;
          pendingCancel = null;
          const got = dut.bestMove(depth);
          const exp = oracleBestMove(depth);
          record(`bestMove(${depth}) -> ${formatResult(got)}`);
          if (!sameSearchResult(got, exp)) {
            fail(
              `bestMove(${depth}) diverged from oracle:\n` +
                `  DUT:    ${formatResult(got)}\n` +
                `  Oracle: ${formatResult(exp)}`,
            );
          }
        } else {
          applyBoardMutation();
        }
      }

      // Drain remaining paused callbacks in random order and verify every search terminates cleanly
      while (paused.length > 0) {
        await resumeRandomPaused();
      }
      await Promise.all(allRuns.map((r) => r.promise));

      for (const { run } of allRuns) {
        if (run.terminal !== "finished" && run.terminal !== "interrupted") {
          fail(`ID#${run.searchId} ended without terminal event (got ${run.terminal})`);
        }
      }

      // Final trajectory-equivalence check against uninterrupted oracle
      assertEngineMatchesOracle("end of trial");
      if (!truthIsOver(truth) && activeHasPlayable(truth)) {
        const finalDut = dut.bestMove(2);
        const finalOracle = oracleBestMove(2);
        if (!sameSearchResult(finalDut, finalOracle)) {
          fail(
            `Final bestMove(2) diverged from oracle:\n` +
              `  DUT:    ${formatResult(finalDut)}\n` +
              `  Oracle: ${formatResult(finalOracle)}`,
          );
        }
      }
    }

    // Verify dispose() while paused in iterativeDeepening interrupts without touching freed memory
    const { setup } = dealSmallGame(rng);
    dut.initialize(setup);
    const statuses = [];
    await dut.iterativeDeepening(async (info) => {
      statuses.push(info.status);
      if (info.status === "ongoing" && info.depth === 1) {
        dut.dispose();
      }
    });
    if (statuses.join(",") !== "ongoing,interrupted") {
      throw new Error(`dispose() mid-search expected ongoing,interrupted, got ${statuses.join(",")}`);
    }
  } finally {
    dut.dispose();
    oracle.dispose();
  }
}

/**
 * Cross-thread Web Worker jittered-interrupt fuzzer.
 * Repeatedly starts deep iterativeDeepening inside a Web Worker and fires
 * Atomics.store(cancelFlag, 0, 1) from the main thread at seeded jittered delays,
 * then asserts clean interruption, cleared cancelFlag, and exact post-unwind
 * equivalence to an uninterrupted reference engine.
 */
export async function runWorkerInterruptFuzzer({
  createEngine,
  bundleUrl,
  seed = 0x51a7beef,
  iterations = 18,
}) {
  const rng = createRng(seed);

  const positions = [
    {
      name: "opening-7v7",
      setup: {
        turn: 1,
        hands: [
          { count: 7 },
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
        ],
      },
      preMoves: [],
    },
    {
      name: "opening-turn0-heavy",
      setup: {
        turn: 0,
        hands: [
          {
            count: 7,
            knownPieces: [
              { left: 6, right: 4 },
              { left: 6, right: 2 },
              { left: 5, right: 5 },
              { left: 5, right: 3 },
              { left: 4, right: 2 },
              { left: 3, right: 1 },
              { left: 2, right: 0 },
            ],
          },
          { count: 7 },
        ],
      },
      preMoves: [],
    },
    {
      name: "midgame-after-open",
      setup: {
        turn: 0,
        hands: [
          { count: 6 },
          {
            count: 6,
            knownPieces: [
              { left: 5, right: 5 },
              { left: 5, right: 2 },
              { left: 4, right: 2 },
              { left: 4, right: 1 },
              { left: 3, right: 0 },
              { left: 2, right: 0 },
            ],
          },
        ],
        boneyard: { count: 16 },
      },
      preMoves: [{ piece: { left: 6, right: 5 }, side: "left" }],
    },
  ];

  // Precompute exact uninterrupted reference snapshots for each position
  const refEngine = await createEngine();
  const refs = new Map();
  try {
    for (const pos of positions) {
      refEngine.initialize(pos.setup);
      for (const mv of pos.preMoves) refEngine.playMove(mv);
      refs.set(pos.name, refEngine.bestMove(3));
    }
  } finally {
    refEngine.dispose();
  }

  // Keep one persistent Worker alive across all jittered interrupts to stress reuse & memory stability
  const worker = new Worker("/tests/cancel-worker.mjs", { type: "module" });
  try {
    for (let i = 0; i < iterations; i++) {
      const pos = positions[rng.int(positions.length)];
      const triggerDepth = 1 + rng.int(3); // 1..3
      const delayMs = rng.int(16); // 0..15ms async jitter into deep C recursion

      const outcome = await new Promise((resolvePromise, rejectPromise) => {
        const timeout = setTimeout(() => {
          rejectPromise(
            new Error(
              `Worker interrupt fuzzer timed out (seed=0x${seed.toString(16)} iter=${i} pos=${pos.name} triggerDepth=${triggerDepth} delayMs=${delayMs})`,
            ),
          );
        }, 15_000);

        worker.onerror = (err) => {
          clearTimeout(timeout);
          rejectPromise(new Error(err.message || "Worker error"));
        };

        worker.onmessage = (event) => {
          const msg = event.data;
          if (msg.type === "searching") {
            if (delayMs === 0) {
              Atomics.store(msg.cancelFlag, 0, 1);
            } else {
              setTimeout(() => Atomics.store(msg.cancelFlag, 0, 1), delayMs);
            }
          } else if (msg.type === "done") {
            clearTimeout(timeout);
            resolvePromise(msg);
          } else if (msg.type === "error") {
            clearTimeout(timeout);
            rejectPromise(new Error(msg.error));
          }
        };

        worker.postMessage({
          bundleUrl,
          setup: pos.setup,
          preMoves: pos.preMoves,
          triggerDepth,
          recoveryDepth: 3,
        });
      });

      const ctx = `seed=0x${seed.toString(16)} iter=${i} pos=${pos.name} triggerDepth=${triggerDepth} delayMs=${delayMs}`;
      if (outcome.finalStatus !== "interrupted") {
        throw new Error(`${ctx}: expected finalStatus="interrupted", got "${outcome.finalStatus}"`);
      }
      if (outcome.cancelFlagAfter !== 0) {
        throw new Error(`${ctx}: cancelFlag remained ${outcome.cancelFlagAfter} after interruption`);
      }
      const expected = refs.get(pos.name);
      if (!sameSearchResult(outcome.recovered, expected)) {
        throw new Error(
          `${ctx}: post-interrupt bestMove(3) diverged from uninterrupted reference!\n` +
            `  Worker: ${formatResult(outcome.recovered)}\n` +
            `  Ref:    ${formatResult(expected)}`,
        );
      }
    }
  } finally {
    worker.terminate();
  }
}
