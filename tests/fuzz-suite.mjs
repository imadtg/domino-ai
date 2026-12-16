function createRng(seed) {
  let state = seed >>> 0;
  return {
    nextUint() {
      state = (state + 0x6d2b79f5) >>> 0;
      let t = state;
      t = Math.imul(t ^ (t >>> 15), t | 1);
      t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
      return ((t ^ (t >>> 14)) >>> 0);
    },
    int(bound) {
      return this.nextUint() % bound;
    },
  };
}

function assert(cond, msg) {
  if (!cond) throw new Error(msg);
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

function moveLegal(truth, move) {
  const key = pieceKey(move.piece.left, move.piece.right);
  if (truth.owners.get(key) !== truth.turn) return false;
  if (truth.snakeEmpty) return true;
  if (move.side === "left") return move.piece.right === truth.snakeLeft;
  if (move.side === "right") return move.piece.left === truth.snakeRight;
  return false;
}

function truthIsOver(truth) {
  return truth.passCounter === 2 || truth.counts[0] === 0 || truth.counts[1] === 0;
}

function applyTruthPlay(truth, move) {
  const key = pieceKey(move.piece.left, move.piece.right);
  truth.owners.set(key, -1);
  truth.counts[truth.turn]--;
  truth.played++;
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

function verifyEngine(engine, truth, ctx) {
  assert(
    engine.turn === truth.turn,
    `${ctx}: turn expected ${truth.turn}, got ${engine.turn}`,
  );
  assert(
    engine.handSize(0) === truth.counts[0],
    `${ctx}: handSize(0) expected ${truth.counts[0]}, got ${engine.handSize(0)}`,
  );
  assert(
    engine.handSize(1) === truth.counts[1],
    `${ctx}: handSize(1) expected ${truth.counts[1]}, got ${engine.handSize(1)}`,
  );
  assert(
    engine.boneyardSize === truth.counts[2],
    `${ctx}: boneyardSize expected ${truth.counts[2]}, got ${engine.boneyardSize}`,
  );
  assert(
    engine.handSize(0) + engine.handSize(1) + engine.boneyardSize + truth.played === 28,
    `${ctx}: tile conservation violated`,
  );
  assert(
    engine.isOver === truthIsOver(truth),
    `${ctx}: isOver expected ${truthIsOver(truth)}, got ${engine.isOver}`,
  );
}

function deferred() {
  let resolve;
  const promise = new Promise((r) => {
    resolve = r;
  });
  return { promise, resolve };
}

export async function runWasmFuzzSuite({
  createEngine,
  seed = 0xd0b1405e,
  games = 25,
}) {
  const rng = createRng(seed);
  const engines = [await createEngine(), await createEngine()];

  try {
    for (let gameIdx = 0; gameIdx < games; gameIdx++) {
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

      const shape = rng.int(4);
      let h0;
      let h1;
      if (shape < 2) {
        h0 = 7;
        h1 = 7;
      } else if (shape === 2) {
        h0 = 2 + rng.int(6);
        h1 = 2 + rng.int(6);
      } else {
        h0 = 10 + rng.int(5);
        h1 = 10 + rng.int(19 - h0);
      }
      const by = 28 - h0 - h1;

      const p0Pieces = deck.slice(0, h0);
      const p1Pieces = deck.slice(h0, h0 + h1);
      const byStack = deck.slice(h0 + h1);

      const owners = new Map();
      for (const p of p0Pieces) owners.set(pieceKey(p.left, p.right), 0);
      for (const p of p1Pieces) owners.set(pieceKey(p.left, p.right), 1);
      for (const p of byStack) owners.set(pieceKey(p.left, p.right), 2);

      const truth = {
        owners,
        counts: [h0, h1, by],
        played: 0,
        snakeEmpty: true,
        snakeLeft: -1,
        snakeRight: -1,
        turn: rng.int(2),
        passCounter: 0,
      };

      const explicitBoneyard = rng.int(2) === 0 ? { count: by } : undefined;
      engines[0].initialize({
        turn: truth.turn,
        hands: [
          { count: h0, knownPieces: p0Pieces },
          {
            count: h1,
            absentPieces: byStack.length > 0 && rng.int(2) === 0 ? [byStack[0]] : undefined,
          },
        ],
        boneyard: explicitBoneyard,
      });
      engines[1].initialize({
        turn: truth.turn,
        hands: [
          {
            count: h0,
            absentPieces: byStack.length > 0 && rng.int(2) === 0 ? [byStack[0]] : undefined,
          },
          { count: h1, knownPieces: p1Pieces },
        ],
        boneyard: explicitBoneyard,
      });

      const baseCtx = `seed=0x${seed.toString(16)} game=${gameIdx}`;
      verifyEngine(engines[0], truth, `${baseCtx} init e0`);
      verifyEngine(engines[1], truth, `${baseCtx} init e1`);

      let ply = 0;
      while (!truthIsOver(truth)) {
        ply++;
        const ctx = `${baseCtx} ply=${ply}`;
        assert(ply <= 120, `${ctx}: exceeded 120 plies`);

        const active = truth.turn;
        const other = 1 - active;

        let hasPlayable = false;
        for (const [key, owner] of truth.owners.entries()) {
          if (owner === active) {
            const [l, r] = key.split("|").map(Number);
            if (piecePlayable(truth, { left: l, right: r })) {
              hasPlayable = true;
              break;
            }
          }
        }

        if (!hasPlayable) {
          let unplayableDrawn = 0;
          let playableTile = null;

          while (truth.counts[2] > 0) {
            const drawn = byStack.pop();
            truth.owners.set(pieceKey(drawn.left, drawn.right), active);
            truth.counts[active]++;
            truth.counts[2]--;

            engines[active].perfectPick(drawn);
            verifyEngine(engines[active], truth, `${ctx} perfectPick active`);

            if (piecePlayable(truth, drawn)) {
              playableTile = drawn;
              break;
            }
            unplayableDrawn++;
          }

          if (unplayableDrawn > 0 || (playableTile && rng.int(2) === 0)) {
            engines[other].imperfectPick(unplayableDrawn);
          }

          if (playableTile) {
            engines[other].perfectPick(playableTile);
            verifyEngine(engines[other], truth, `${ctx} perfectPick other`);
          } else {
            verifyEngine(engines[other], truth, `${ctx} imperfectPick other`);
            truth.turn = other;
            truth.passCounter++;
            engines[0].pass();
            engines[1].pass();
            verifyEngine(engines[0], truth, `${ctx} pass e0`);
            verifyEngine(engines[1], truth, `${ctx} pass e1`);
            continue;
          }
        }

        const activeEngine = engines[active];
        const depth =
          truth.counts[0] + truth.counts[1] <= 6 && truth.counts[2] === 0
            ? Number.POSITIVE_INFINITY
            : 1 + rng.int(2);

        const res = activeEngine.bestMove(depth);
        assert(res.status === "success", `${ctx}: bestMove status=${res.status}`);
        assert(
          moveLegal(truth, res.bestMove),
          `${ctx}: illegal bestMove ${res.bestMove.side} [${res.bestMove.piece.left}|${res.bestMove.piece.right}]`,
        );
        assert(
          Number.isFinite(res.score) && Math.abs(res.score) <= 168.001,
          `${ctx}: out-of-bounds score ${res.score}`,
        );
        assert(res.numberOfExploredNodes > 0, `${ctx}: explored 0 nodes`);

        // Randomly fuzz mid-search cancellation, supersession, and board mutation
        let moveAlreadyPlayedOnActive = false;
        if (rng.int(5) === 0) {
          const mode = rng.int(4);
          if (mode === 0) {
            // Cancel during await onProgress
            const statuses = [];
            await activeEngine.iterativeDeepening(async (info) => {
              statuses.push(info.status);
              if (info.status === "ongoing" && info.depth === 1) {
                activeEngine.cancelSearch();
              }
            });
            assert(
              statuses.join(",") === "ongoing,interrupted",
              `${ctx} fuzz-cancel: got ${statuses.join(",")}`,
            );
            assert(
              Atomics.load(activeEngine.cancelFlag, 0) === 0,
              `${ctx} fuzz-cancel: cancelFlag not cleared`,
            );
          } else if (mode === 1) {
            // Competing bestMove during paused iterativeDeepening
            const statuses = [];
            await activeEngine.iterativeDeepening(async (info) => {
              statuses.push(info.status);
              if (info.status === "ongoing" && info.depth === 1) {
                const sub = activeEngine.bestMove(1);
                assert(sub.status === "success", `${ctx} fuzz-supersede-bestMove failed`);
              }
            });
            assert(
              statuses.join(",") === "ongoing,interrupted",
              `${ctx} fuzz-supersede-bestMove: got ${statuses.join(",")}`,
            );
          } else if (mode === 2) {
            // Two overlapping iterativeDeepening calls + cancel targeted at second
            const gateA = deferred();
            const gateB = deferred();
            const aReached = deferred();
            const bReached = deferred();
            const statusesA = [];
            const statusesB = [];

            const runA = activeEngine.iterativeDeepening(async (info) => {
              statusesA.push(info.status);
              if (info.status === "ongoing" && info.depth === 1) {
                aReached.resolve();
                await gateA.promise;
              }
            });
            await aReached.promise;

            const runB = activeEngine.iterativeDeepening(async (info) => {
              statusesB.push(info.status);
              if (info.status === "ongoing" && info.depth === 1) {
                bReached.resolve();
                await gateB.promise;
              }
            });
            await bReached.promise;

            activeEngine.cancelSearch();
            gateA.resolve();
            await runA;
            assert(
              statusesA.join(",") === "ongoing,interrupted",
              `${ctx} fuzz-overlap A: got ${statusesA.join(",")}`,
            );
            assert(
              Atomics.load(activeEngine.cancelFlag, 0) === 1,
              `${ctx} fuzz-overlap: superseded A consumed B's cancelFlag`,
            );

            gateB.resolve();
            await runB;
            assert(
              statusesB.join(",") === "ongoing,interrupted",
              `${ctx} fuzz-overlap B: got ${statusesB.join(",")}`,
            );
            assert(
              Atomics.load(activeEngine.cancelFlag, 0) === 0,
              `${ctx} fuzz-overlap: B did not clear cancelFlag`,
            );
          } else {
            // Mutate board (playMove) during await onProgress
            const statuses = [];
            await activeEngine.iterativeDeepening(async (info) => {
              statuses.push(info.status);
              if (info.status === "ongoing" && info.depth === 1) {
                activeEngine.playMove(res.bestMove);
              }
            });
            assert(
              statuses.join(",") === "ongoing,interrupted",
              `${ctx} fuzz-mutate: got ${statuses.join(",")}`,
            );
            moveAlreadyPlayedOnActive = true;
          }
        }

        applyTruthPlay(truth, res.bestMove);
        if (!moveAlreadyPlayedOnActive) {
          activeEngine.playMove(res.bestMove);
        }
        engines[other].playMove(res.bestMove);
        verifyEngine(engines[0], truth, `${ctx} play e0`);
        verifyEngine(engines[1], truth, `${ctx} play e1`);
      }
    }
  } finally {
    engines[0].dispose();
    engines[1].dispose();
  }
}
