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
  readonly selfPlayer: number;
  readonly boneyardIndex: number;
  readonly turn: number;
  readonly isOver: boolean;

  handSize(player: number): number;
  cancelSearch(): void;
  initialize(setup: GameSetup): void;
  playMove(move: Move): void;
  pass(): void;
  perfectPick(piece: Piece): void;
  imperfectPick(count: number): void;
  debugPrint(): void;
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
  const m = await createModule(options);
  const print = options.print ?? console.log;

  m._init_fact();
  const fallbackAddr = m._get_fallback_ptr();
  let gamePtr = allocGame();
  let stateVersion = 0;

  function allocGame(): number {
    const ptr = m._alloc_game();
    if (!ptr) {
      throw new Error("domino-ai: failed to allocate game state");
    }
    m._init_game(ptr);
    return ptr;
  }

  function requireGamePtr(): number {
    if (!gamePtr) {
      throw new Error("domino-ai: engine has been disposed");
    }
    return gamePtr;
  }

  function assertPiece(piece: Piece): void {
    const pips = m._get_pips();
    if (
      !Number.isInteger(piece.left) ||
      !Number.isInteger(piece.right) ||
      piece.left < 0 ||
      piece.left >= pips ||
      piece.right < 0 ||
      piece.right >= pips
    ) {
      throw new Error(
        `domino-ai: piece pips must be integers in [0, ${pips - 1}], received [${piece.left}|${piece.right}]`,
      );
    }
  }

  function assertPlayerIndex(
    player: number,
    label: string,
    maxInclusive = m._get_number_of_players() - 1,
  ): void {
    if (!Number.isInteger(player) || player < 0 || player > maxInclusive) {
      throw new Error(
        `domino-ai: ${label} must be an integer in [0, ${maxInclusive}], received ${player}`,
      );
    }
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

  function searchDepth(depth: number): AiSearchResult {
    const ptr = requireGamePtr();
    if (
      depth !== Number.POSITIVE_INFINITY &&
      (!Number.isInteger(depth) || depth < 1)
    ) {
      throw new Error(
        `domino-ai: depth must be a positive integer or Infinity, received ${depth}`,
      );
    }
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
    try {
      m._get_playing_moves(
        ptr,
        playingMovesArrPtr,
        numberOfPlayingMovesPtr,
        cantPassPtr,
      );
      const numberOfPlayingMoves = m._deref_int(numberOfPlayingMovesPtr);
      if (numberOfPlayingMoves <= 0) {
        throw new Error("domino-ai: no legal playing moves available");
      }
      m._populate_move_by_ai(
        ptr,
        movePtr,
        playingMovesArrPtr,
        numberOfPlayingMoves,
        cDepth,
        scorePtr,
        numberOfExploredNodesPtr,
      );
      if (m._get_fallback()) {
        m._reset_fallback();
        return { status: "aborted" };
      }
      const RIGHT = m._get_RIGHT();
      return {
        status: "success",
        bestMove: {
          piece: {
            left: m._get_left_of_move(movePtr),
            right: m._get_right_of_move(movePtr),
          },
          side: m._get_type_of_move(movePtr) === RIGHT ? "right" : "left",
        },
        score: m._deref_float(scorePtr),
        numberOfExploredNodes: m._deref_int(numberOfExploredNodesPtr),
      };
    } finally {
      freeAll(
        cantPassPtr,
        numberOfPlayingMovesPtr,
        playingMovesArrPtr,
        movePtr,
        scorePtr,
        numberOfExploredNodesPtr,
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

    get selfPlayer(): number {
      return m._get_self();
    },

    get boneyardIndex(): number {
      return m._get_boneyard();
    },

    get turn(): number {
      return m._get_turn(requireGamePtr());
    },

    get isOver(): boolean {
      return m._over(requireGamePtr()) !== 0;
    },

    handSize(player: number): number {
      const ptr = requireGamePtr();
      assertPlayerIndex(player, "player", m._get_boneyard());
      return m._get_hand_size(ptr, player);
    },

    cancelSearch(): void {
      Atomics.store(getCancelFlag(), 0, 1);
    },

    initialize(setup: GameSetup): void {
      const prevGamePtr = requireGamePtr();
      const np = m._get_number_of_players();
      const pips = m._get_pips();
      const dcount = (pips * (pips + 1)) / 2;

      if (setup.hands.length !== np) {
        throw new Error(
          `domino-ai: expected ${np} player hands, received ${setup.hands.length}`,
        );
      }
      assertPlayerIndex(setup.turn, "setup.turn");

      const playersTotal = setup.hands.reduce((sum, h) => sum + h.count, 0);
      const boneyard: HandSetup = setup.boneyard ?? {
        count: dcount - playersTotal,
      };
      const allHands: HandSetup[] = [...setup.hands, boneyard];

      // build the replacement game completely before releasing the prior one
      const nextGamePtr = allocGame();
      try {
        allHands.forEach(({ count }, playerIndex) =>
          m._set_hand_size(nextGamePtr, playerIndex, count),
        );
        const hands = m._get_hands(nextGamePtr);
        for (let i = 0; i < allHands.length; i++) {
          for (const piece of allHands[i].knownPieces ?? []) {
            assertPiece(piece);
            m._collapse_piece(i, hands, piece.left, piece.right);
          }
          for (const piece of allHands[i].absentPieces ?? []) {
            assertPiece(piece);
            m._absent_piece(i, hands, piece.left, piece.right);
          }
        }
        m._emit_collapse(hands);
        m._set_turn(nextGamePtr, setup.turn);
      } catch (err) {
        m._free_game(nextGamePtr);
        throw err;
      }

      m._free_game(prevGamePtr);
      gamePtr = nextGamePtr;
      stateVersion++;
    },

    playMove(move: Move): void {
      const ptr = requireGamePtr();
      assertPiece(move.piece);
      withScratchMove((movePtr) => {
        const LEFT = m._get_LEFT();
        const RIGHT = m._get_RIGHT();
        m._populate_move_from_components(
          movePtr,
          move.side === "right" ? RIGHT : LEFT,
          move.piece.left,
          move.piece.right,
        );
        m._play_move_by_pointer(ptr, movePtr);
      });
      stateVersion++;
    },

    pass(): void {
      m._pass(requireGamePtr());
      stateVersion++;
    },

    perfectPick(piece: Piece): void {
      const ptr = requireGamePtr();
      assertPiece(piece);
      withScratchMove((movePtr) => {
        const PERFECT_PICK = m._get_PERFECT_PICK();
        m._populate_move_from_components(
          movePtr,
          PERFECT_PICK,
          piece.left,
          piece.right,
        );
        m._perfect_pick_by_pointer(ptr, movePtr);
      });
      stateVersion++;
    },

    imperfectPick(count: number): void {
      const ptr = requireGamePtr();
      withScratchMove((movePtr) => {
        m._populate_imperfect_picking_move(movePtr, count);
        m._imperfect_pick_by_pointer(ptr, movePtr);
      });
      stateVersion++;
    },

    debugPrint(): void {
      const ptr = requireGamePtr();
      const cantPassPtr = m._alloc_int();
      const numberOfPlayingMovesPtr = m._alloc_int();
      const playingMovesArrPtr = m._alloc_max_move_arr();
      const numberOfPickingMovesPtr = m._alloc_int();
      const pickingMovesArrPtr = m._alloc_max_move_arr();
      const numberOfPlayablePickingMovesPtr = m._alloc_int();
      const playablePickingMovesArrPtr = m._alloc_max_move_arr();
      try {
        m._print_game(ptr);
        m._get_playing_moves(
          ptr,
          playingMovesArrPtr,
          numberOfPlayingMovesPtr,
          cantPassPtr,
        );
        const numberOfPlayingMoves = m._deref_int(numberOfPlayingMovesPtr);
        m._print_playing_moves(playingMovesArrPtr, numberOfPlayingMoves);
        print(`${numberOfPlayingMoves} moves`);
        m._get_playable_perfect_picking_moves(
          ptr,
          playablePickingMovesArrPtr,
          numberOfPlayablePickingMovesPtr,
        );
        m._get_perfect_picking_moves(
          ptr,
          pickingMovesArrPtr,
          numberOfPickingMovesPtr,
        );
        const numberOfPickingMoves = m._deref_int(numberOfPickingMovesPtr);
        const numberOfPlayablePickingMoves = m._deref_int(
          numberOfPlayablePickingMovesPtr,
        );
        const passProbability = m._pass_probability_from_num_moves(
          ptr,
          numberOfPlayingMoves,
        );
        m._print_picking_moves(pickingMovesArrPtr, numberOfPickingMoves);
        m._print_picking_moves(
          playablePickingMovesArrPtr,
          numberOfPlayablePickingMoves,
        );
        print(`pass prob = ${passProbability}`);
        const unplayablePickProbability =
          m._pick_unplayable_domino_probability_from_moves(
            ptr,
            playablePickingMovesArrPtr,
            numberOfPlayablePickingMoves,
          );
        print(`unplayable pick prob = ${unplayablePickProbability}`);
        if (m._deref_int(cantPassPtr)) {
          print("cant pass");
        }
      } finally {
        freeAll(
          cantPassPtr,
          numberOfPlayingMovesPtr,
          playingMovesArrPtr,
          numberOfPickingMovesPtr,
          pickingMovesArrPtr,
          numberOfPlayablePickingMovesPtr,
          playablePickingMovesArrPtr,
        );
      }
    },

    // clears any prior cancellation flag before starting a fresh single-depth search
    bestMove(depth: number): AiSearchResult {
      requireGamePtr();
      m._reset_fallback();
      return searchDepth(depth);
    },

    // clears any prior cancellation flag at start; throws if no legal playing moves exist
    async iterativeDeepening(
      onProgress: (
        progressInfo: IterativeDeepeningProgressInfo,
      ) => void | Promise<void>,
    ): Promise<void> {
      requireGamePtr();
      const startVersion = stateVersion;
      m._reset_fallback();
      let currentDepth = 1;
      let lastNumberOfExploredNodes = 0;
      let currentNumberOfExploredNodes = 0;
      do {
        const searchResult = searchDepth(currentDepth);
        if (searchResult.status === "aborted") {
          await onProgress({ status: "interrupted" });
          return;
        }
        await onProgress({
          status: "ongoing",
          searchResult,
          depth: currentDepth,
        });
        if (m._get_fallback()) {
          m._reset_fallback();
          await onProgress({ status: "interrupted" });
          return;
        }
        if (stateVersion !== startVersion) {
          await onProgress({ status: "interrupted" });
          return;
        }
        currentDepth++;
        lastNumberOfExploredNodes = currentNumberOfExploredNodes;
        currentNumberOfExploredNodes = searchResult.numberOfExploredNodes;
      } while (currentNumberOfExploredNodes > lastNumberOfExploredNodes);
      await onProgress({ status: "finished" });
    },

    dispose(): void {
      if (gamePtr) {
        m._free_game(gamePtr);
        gamePtr = 0;
        stateVersion++;
      }
    },
  };
}

export default createEngine;
