import { describe, expect, test } from "bun:test";
import type {
  DominoEngine as PublicDominoEngine,
  EngineOptions,
  GameSetup,
  IterativeDeepeningProgressInfo,
  Piece,
} from "../index.d.ts";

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
): GameSetup {
  const totalPieces = 28;
  const boneyardCount = totalPieces - selfPieces.length - opponentCount;
  return {
    turn,
    hands: [
      { pieces: [], count: opponentCount },
      {
        pieces: selfPieces.map((piece) => ({ piece, presence: "certain" })),
        count: selfPieces.length,
      },
    ],
    boneyard: { pieces: [], count: boneyardCount },
  };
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

const BUNDLES = [
  { name: "prod (dist/engine.mjs)", path: "../dist/engine.mjs" },
  { name: "dev (dist/dev/engine.mjs)", path: "../dist/dev/engine.mjs" },
] as const;

for (const bundle of BUNDLES) {
  describe(`DominoEngine [${bundle.name}]`, () => {
    async function loadExports(): Promise<EngineModuleExports> {
      return (await import(bundle.path)) as EngineModuleExports;
    }

    test("creates engine with shared memory and expected C constants", async () => {
      const { createEngine, DominoEngine, default: defaultExport } =
        await loadExports();
      expect(defaultExport).toBe(createEngine);

      const engine = await createEngine({ print: () => {} });
      try {
        expect(engine).toBeInstanceOf(DominoEngine);
        expect(engine.sharedMemory).toBeInstanceOf(SharedArrayBuffer);
        expect(engine.fallbackFlagAddress).toBeGreaterThan(0);
        expect(engine.fallbackFlagAddress % 4).toBe(0);
        expect(engine.numberOfPlayers).toBe(2);
        expect(engine.pips).toBe(7);
        expect(engine.selfPlayer).toBe(1);
        expect(engine.boneyardIndex).toBe(2);
      } finally {
        engine.dispose();
      }
    });

    test("initializes with default selfPlayer, searches bestMove, and applies game transitions", async () => {
      const logs: string[] = [];
      const { createEngine } = await loadExports();
      const engine = await createEngine({
        print: (...args) => logs.push(args.join(" ")),
      });
      try {
        // omit knownPlayer to verify it defaults to SELF (1), not 0
        engine.initialize(makeStandardSetup(SELF_HAND, 1));
        expect(engine.turn).toBe(1);
        expect(engine.isOver).toBe(false);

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

        engine.imperfectPick(1);
        engine.pass();
        expect(engine.turn).toBe(1);

        engine.perfectPick({ left: 0, right: 0 });

        engine.debugPrint();
        const combined = logs.join("\n");
        expect(combined).toContain("moves");
        expect(combined).toContain("pass prob =");
      } finally {
        engine.dispose();
      }
    });

    test("supports clean re-initialization without retaining stale board state", async () => {
      const { createEngine } = await loadExports();
      const engine = await createEngine({ print: () => {} });
      try {
        engine.initialize(makeStandardSetup(SELF_HAND, 1));
        engine.playMove({ piece: { left: 6, right: 6 }, side: "left" });
        expect(engine.turn).toBe(0);

        const secondHand: Piece[] = [{ left: 0, right: 0 }];
        engine.initialize(makeStandardSetup(secondHand, 1, 1));
        expect(engine.turn).toBe(1);

        // if stale snake [6|6] leaked across initialize(), [0|0] would not be playable
        const res = engine.bestMove(2);
        expect(res.status).toBe("success");
        if (res.status !== "success") return;
        expect(res.bestMove.piece).toEqual({ left: 0, right: 0 });
      } finally {
        engine.dispose();
      }
    });

    test("iterativeDeepening finishes on tiny endgame and interrupts via SharedArrayBuffer Atomics.store", async () => {
      const { createEngine } = await loadExports();
      const engine = await createEngine({ print: () => {} });
      try {
        // 1-tile endgame: search tree exhausts quickly and reports "finished"
        engine.initialize(
          {
            turn: 1,
            hands: [
              { pieces: [], count: 1 },
              {
                pieces: [{ piece: { left: 2, right: 2 }, presence: "certain" }],
                count: 1,
              },
            ],
            boneyard: { pieces: [], count: 0 },
          },
          engine.selfPlayer,
        );

        const finishedEvents: IterativeDeepeningProgressInfo[] = [];
        await engine.iterativeDeepening((info) => {
          finishedEvents.push(info);
        });
        expect(finishedEvents.length).toBeGreaterThanOrEqual(2);
        expect(finishedEvents[0]?.status).toBe("ongoing");
        expect(finishedEvents[finishedEvents.length - 1]?.status).toBe(
          "finished",
        );

        // full opening hand: cancel via raw SharedArrayBuffer Atomics.store during onProgress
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
      } finally {
        engine.dispose();
      }
    });

    test("validates arguments, guards no-move positions, and enforces dispose lifecycle", async () => {
      const { createEngine } = await loadExports();
      const engine = await createEngine({ print: () => {} });
      try {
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

        engine.initialize(makeStandardSetup(SELF_HAND, 1));
        expect(() => engine.bestMove(-1)).toThrow();

        // create a position where self has [0|0] only and snake is [6|6] -> 0 playing moves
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
      } finally {
        engine.dispose();
      }

      // idempotent dispose + post-dispose guard
      engine.dispose();
      expect(() => engine.pass()).toThrow("disposed");
      expect(() => engine.bestMove(1)).toThrow("disposed");
    });
  });
}
