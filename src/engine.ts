import createModule from "./index.mjs";

export interface Piece {
  left: number;
  right: number;
}

export type Side = "left" | "right";

export interface Move {
  piece: Piece;
  side: Side;
}

export interface HandSetup {
  count: number;
  knownPieces?: Piece[];
  absentPieces?: Piece[];
}

export interface GameSetup {
  turn: number;
  hands: HandSetup[];
  boneyard?: HandSetup;
}

export interface SuccessfulAiSearchResult {
  status: "success";
  bestMove: Move;
  score: number;
  numberOfExploredNodes: number;
  pruned: boolean;
  hitHorizon: boolean;
}

export interface AbortedAiSearchResult {
  status: "aborted";
}

export type AiSearchResult = SuccessfulAiSearchResult | AbortedAiSearchResult;

export type IterativeDeepeningProgressInfo =
  | { status: "ongoing"; searchResult: SuccessfulAiSearchResult; depth: number }
  | { status: "interrupted" }
  | { status: "finished" };

export interface EngineOptions {
  print?: (...args: string[]) => void;
  printErr?: (...args: string[]) => void;
  locateFile?: (path: string, prefix: string) => string;
}

export interface DominoEngine {
  readonly cancelFlag: Int32Array;
  readonly numberOfPlayers: number;
  readonly pips: number;
  readonly turn: number;
  readonly isOver: boolean;
  readonly boneyardSize: number;

  handSize(player: number): number;
  cancelSearch(): void;
  initialize(setup: GameSetup): void;
  playMove(move: Move): void;
  pass(): void;
  perfectPick(piece: Piece): void;
  imperfectPick(count: number): void;
  bestMove(depth: number): AiSearchResult;
  iterativeDeepening(
    onProgress: (
      progressInfo: IterativeDeepeningProgressInfo,
    ) => void | Promise<void>,
  ): Promise<void>;
  dispose(): void;
}

export async function createEngine(
  options: EngineOptions = {},
): Promise<DominoEngine> {
  const m = await createModule({ ...options });

  m._init_fact();
  const fallbackAddr = m._get_fallback_ptr();
  let gamePtr = allocGame();
  let stateEpoch = 0;
  let searchEpoch = 0;

  function allocGame(): number {
    const ptr = m._alloc_game();
    m._init_game(ptr);
    return ptr;
  }

  function freeAll(...ptrs: number[]): void {
    for (const ptr of ptrs) {
      if (ptr) {
        m._free_ptr(ptr);
      }
    }
  }

  function withScratchMove(fn: (movePtr: number) => void): void {
    const movePtr = m._alloc_move();
    try {
      fn(movePtr);
    } finally {
      freeAll(movePtr);
    }
  }

  function getCancelFlag(): Int32Array {
    const buffer = m.wasmMemory?.buffer;
    if (!(buffer instanceof SharedArrayBuffer)) {
      throw new Error(
        "domino-ai: WASM module was not initialized with SharedArrayBuffer",
      );
    }
    return new Int32Array(buffer, fallbackAddr, 1);
  }

  function searchDepth(depth: number, prune: boolean): AiSearchResult {
    const cDepth = depth === Number.POSITIVE_INFINITY ? -1 : depth;
    if (m._get_fallback()) {
      m._reset_fallback();
      return { status: "aborted" };
    }
    const cantPassPtr = m._alloc_int();
    const numberOfPlayingMovesPtr = m._alloc_int();
    const playingMovesArrPtr = m._alloc_max_move_arr();
    const movePtr = m._alloc_move();
    const scorePtr = m._alloc_float();
    const numberOfExploredNodesPtr = m._alloc_int();
    const prunedPtr = m._alloc_int();
    const hitHorizonPtr = m._alloc_int();
    try {
      m._get_playing_moves(
        gamePtr,
        playingMovesArrPtr,
        numberOfPlayingMovesPtr,
        cantPassPtr,
      );
      const numberOfPlayingMoves = m._deref_int(numberOfPlayingMovesPtr);
      if (numberOfPlayingMoves <= 0) {
        throw new Error("domino-ai: no legal playing moves available");
      }
      m._populate_move_by_ai(
        gamePtr,
        movePtr,
        playingMovesArrPtr,
        numberOfPlayingMoves,
        cDepth,
        prune ? 1 : 0,
        scorePtr,
        numberOfExploredNodesPtr,
        prunedPtr,
        hitHorizonPtr,
      );
      if (m._get_fallback()) {
        m._reset_fallback();
        return { status: "aborted" };
      }
      const RIGHT = m._get_RIGHT();
      const rawScore = m._deref_float(scorePtr);
      const score =
        rawScore === 0 ? 0 : m._get_turn(gamePtr) === 0 ? -rawScore : rawScore;
      return {
        status: "success",
        bestMove: {
          piece: {
            left: m._get_left_of_move(movePtr),
            right: m._get_right_of_move(movePtr),
          },
          side: m._get_type_of_move(movePtr) === RIGHT ? "right" : "left",
        },
        score,
        numberOfExploredNodes: m._deref_int(numberOfExploredNodesPtr),
        pruned: m._deref_int(prunedPtr) !== 0,
        hitHorizon: m._deref_int(hitHorizonPtr) !== 0,
      };
    } finally {
      freeAll(
        cantPassPtr,
        numberOfPlayingMovesPtr,
        playingMovesArrPtr,
        movePtr,
        scorePtr,
        numberOfExploredNodesPtr,
        prunedPtr,
        hitHorizonPtr,
      );
    }
  }

  return {
    // 1-element Int32Array view over shared memory for cross-thread Atomics.store(cancelFlag, 0, 1)
    get cancelFlag(): Int32Array {
      return getCancelFlag();
    },

    get numberOfPlayers(): number {
      return m._get_number_of_players();
    },

    get pips(): number {
      return m._get_pips();
    },

    get turn(): number {
      return m._get_turn(gamePtr);
    },

    get isOver(): boolean {
      return m._over(gamePtr) !== 0;
    },

    get boneyardSize(): number {
      return m._get_hand_size(gamePtr, m._get_boneyard());
    },

    handSize(player: number): number {
      return m._get_hand_size(gamePtr, player);
    },

    cancelSearch(): void {
      Atomics.store(getCancelFlag(), 0, 1);
    },

    initialize(setup: GameSetup): void {
      const pips = m._get_pips();
      const dcount = (pips * (pips + 1)) / 2;
      const playersTotal = setup.hands.reduce((sum, h) => sum + h.count, 0);
      const boneyard: HandSetup = setup.boneyard ?? {
        count: dcount - playersTotal,
      };
      const allHands: HandSetup[] = [...setup.hands, boneyard];

      m._free_game(gamePtr);
      gamePtr = allocGame();
      stateEpoch++;

      allHands.forEach(({ count }, playerIndex) =>
        m._set_hand_size(gamePtr, playerIndex, count),
      );
      const hands = m._get_hands(gamePtr);
      for (let i = 0; i < allHands.length; i++) {
        for (const piece of allHands[i].knownPieces ?? []) {
          m._collapse_piece(i, hands, piece.left, piece.right);
        }
        for (const piece of allHands[i].absentPieces ?? []) {
          m._absent_piece(i, hands, piece.left, piece.right);
        }
      }
      m._emit_collapse(hands);
      m._set_turn(gamePtr, setup.turn);
    },

    playMove(move: Move): void {
      withScratchMove((movePtr) => {
        const LEFT = m._get_LEFT();
        const RIGHT = m._get_RIGHT();
        m._populate_move_from_components(
          movePtr,
          move.side === "right" ? RIGHT : LEFT,
          move.piece.left,
          move.piece.right,
        );
        m._play_move_by_pointer(gamePtr, movePtr);
      });
      stateEpoch++;
    },

    pass(): void {
      m._pass(gamePtr);
      stateEpoch++;
    },

    perfectPick(piece: Piece): void {
      withScratchMove((movePtr) => {
        const PERFECT_PICK = m._get_PERFECT_PICK();
        m._populate_move_from_components(
          movePtr,
          PERFECT_PICK,
          piece.left,
          piece.right,
        );
        m._perfect_pick_by_pointer(gamePtr, movePtr);
      });
      stateEpoch++;
    },

    imperfectPick(count: number): void {
      withScratchMove((movePtr) => {
        m._populate_imperfect_picking_move(movePtr, count);
        m._imperfect_pick_by_pointer(gamePtr, movePtr);
      });
      stateEpoch++;
    },

    // clears any prior cancellation flag before starting a fresh single-depth search
    bestMove(depth: number): AiSearchResult {
      searchEpoch++;
      m._reset_fallback();
      return searchDepth(depth, true);
    },

    // clears any prior cancellation flag at start; throws if no legal playing moves exist
    async iterativeDeepening(
      onProgress: (
        progressInfo: IterativeDeepeningProgressInfo,
      ) => void | Promise<void>,
    ): Promise<void> {
      const startStateEpoch = stateEpoch;
      const startSearchEpoch = ++searchEpoch;
      m._reset_fallback();

      const cantPassPtr = m._alloc_int();
      const numberOfPlayingMovesPtr = m._alloc_int();
      const playingMovesArrPtr = m._alloc_max_move_arr();
      const movePtr = m._alloc_move();
      const scorePtr = m._alloc_float();
      const numberOfExploredNodesPtr = m._alloc_int();
      const prunedPtr = m._alloc_int();
      const hitHorizonPtr = m._alloc_int();
      try {
        m._get_playing_moves(
          gamePtr,
          playingMovesArrPtr,
          numberOfPlayingMovesPtr,
          cantPassPtr,
        );
        const numberOfPlayingMoves = m._deref_int(numberOfPlayingMovesPtr);
        if (numberOfPlayingMoves <= 0) {
          throw new Error("domino-ai: no legal playing moves available");
        }
        const rootTurn = m._get_turn(gamePtr);
        const RIGHT = m._get_RIGHT();
        m._bf_start_search(gamePtr, playingMovesArrPtr, numberOfPlayingMoves);

        let step = 1;
        let stepBudget = 16;
        for (;;) {
          if (m._get_fallback()) {
            m._reset_fallback();
            await onProgress({ status: "interrupted" });
            return;
          }
          const solved = m._bf_step_search(
            stepBudget,
            movePtr,
            scorePtr,
            numberOfExploredNodesPtr,
            prunedPtr,
            hitHorizonPtr,
          );
          if (m._get_fallback()) {
            m._reset_fallback();
            await onProgress({ status: "interrupted" });
            return;
          }
          const rawScore = m._deref_float(scorePtr);
          const score =
            rawScore === 0 ? 0 : rootTurn === 0 ? -rawScore : rawScore;
          const searchResult: SuccessfulAiSearchResult = {
            status: "success",
            bestMove: {
              piece: {
                left: m._get_left_of_move(movePtr),
                right: m._get_right_of_move(movePtr),
              },
              side: m._get_type_of_move(movePtr) === RIGHT ? "right" : "left",
            },
            score,
            numberOfExploredNodes: m._deref_int(numberOfExploredNodesPtr),
            pruned: m._deref_int(prunedPtr) !== 0,
            hitHorizon: m._deref_int(hitHorizonPtr) !== 0,
          };
          await onProgress({
            status: "ongoing",
            searchResult,
            depth: step,
          });
          if (
            stateEpoch !== startStateEpoch ||
            searchEpoch !== startSearchEpoch
          ) {
            await onProgress({ status: "interrupted" });
            return;
          }
          if (m._get_fallback()) {
            m._reset_fallback();
            await onProgress({ status: "interrupted" });
            return;
          }
          if (solved) {
            break;
          }
          step++;
          if (stepBudget < 65536) {
            stepBudget *= 2;
          }
        }
      } finally {
        freeAll(
          cantPassPtr,
          numberOfPlayingMovesPtr,
          playingMovesArrPtr,
          movePtr,
          scorePtr,
          numberOfExploredNodesPtr,
          prunedPtr,
          hitHorizonPtr,
        );
      }
      await onProgress({ status: "finished" });
    },

    dispose(): void {
      if (gamePtr) {
        m._free_game(gamePtr);
        gamePtr = 0;
        stateEpoch++;
      }
    },
  };
}

export default createEngine;
