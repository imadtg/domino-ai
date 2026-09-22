import createModule from "./dist/index.mjs";
import type { DominoAiModule } from "./dist/index.mjs";

export interface Piece {
  left: number;
  right: number;
}

export type Side = "left" | "right";

export interface Move {
  piece: Piece;
  side: Side;
}

export type Presence = "certain" | "possible";

export interface PiecePresence {
  piece: Piece;
  presence: Presence;
}

export interface HandInfo {
  pieces: PiecePresence[];
  count: number;
}

export interface GameSetup {
  turn: number;
  hands: HandInfo[];
  boneyard: HandInfo;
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

const DEFAULT_PRINT = (...args: string[]) => {
  console.log(args.join(" "));
};

export class DominoEngine {
  private module: DominoAiModule;
  private gamePtr: number;
  private fallbackAddr: number;

  private constructor(module: DominoAiModule) {
    this.module = module;
    this.module._init_fact();
    this.fallbackAddr = this.module._get_fallback_ptr();
    this.gamePtr = this.allocGame();
  }

  static async create(options: EngineOptions = {}): Promise<DominoEngine> {
    const module = await createModule({
      print: DEFAULT_PRINT,
      ...options,
    });
    return new DominoEngine(module);
  }

  private allocGame(): number {
    const gamePtr = this.module._alloc_game();
    if (!gamePtr) {
      throw new Error("domino-ai: failed to allocate game state");
    }
    this.module._init_game(gamePtr);
    return gamePtr;
  }

  get sharedMemory(): SharedArrayBuffer {
    return this.module.wasmMemory.buffer as SharedArrayBuffer;
  }

  // byte address of the cancellation flag inside shared memory, for cross-thread Atomics.store
  get fallbackFlagAddress(): number {
    return this.fallbackAddr;
  }

  cancelSearch(): void {
    const flag = new Int32Array(this.sharedMemory);
    Atomics.store(flag, this.fallbackAddr >>> 2, 1);
  }

  initialize(setup: GameSetup, knownPlayer = 0): void {
    if (setup.hands.length !== 2) {
      throw new Error(
        "domino-ai: only two player games are supported for now",
      );
    }
    const m = this.module;
    [...setup.hands, setup.boneyard].forEach(({ count }, playerIndex) =>
      m._set_hand_size(this.gamePtr, playerIndex, count),
    );
    const hands = m._get_hands(this.gamePtr);
    setup.hands[knownPlayer].pieces.forEach(({ piece }) =>
      m._collapse_piece(knownPlayer, hands, piece.left, piece.right),
    );
    // HACK: assumes the opponent's known pieces are simply absent from the known player's perspective
    const opponent = (knownPlayer + 1) % setup.hands.length;
    setup.hands[opponent].pieces.forEach(({ piece }) =>
      m._absent_piece(knownPlayer, hands, piece.left, piece.right),
    );
    m._emit_collapse(hands);
    m._set_turn(this.gamePtr, setup.turn);
  }

  playMove(move: Move): void {
    this.withScratchMove((movePtr) => {
      const LEFT = this.module._get_LEFT();
      const RIGHT = this.module._get_RIGHT();
      this.module._populate_move_from_components(
        movePtr,
        move.side === "right" ? RIGHT : LEFT,
        move.piece.left,
        move.piece.right,
      );
      this.module._play_move_by_pointer(this.gamePtr, movePtr);
    });
  }

  pass(): void {
    this.module._pass(this.gamePtr);
  }

  perfectPick(piece: Piece): void {
    this.withScratchMove((movePtr) => {
      const PERFECT_PICK = this.module._get_PERFECT_PICK();
      this.module._populate_move_from_components(
        movePtr,
        PERFECT_PICK,
        piece.left,
        piece.right,
      );
      this.module._perfect_pick_by_pointer(this.gamePtr, movePtr);
    });
  }

  imperfectPick(count: number): void {
    this.withScratchMove((movePtr) => {
      this.module._populate_imperfect_picking_move(movePtr, count);
      this.module._imperfect_pick_by_pointer(this.gamePtr, movePtr);
    });
  }

  debugPrint(): void {
    const m = this.module;
    const cantPassPtr = m._alloc_int();
    const numberOfPlayingMovesPtr = m._alloc_int();
    const playingMovesArrPtr = m._alloc_max_move_arr();
    const numberOfPickingMovesPtr = m._alloc_int();
    const pickingMovesArrPtr = m._alloc_max_move_arr();
    const numberOfPlayablePickingMovesPtr = m._alloc_int();
    const playablePickingMovesArrPtr = m._alloc_max_move_arr();
    try {
      m._print_game(this.gamePtr);
      m._get_playing_moves(
        this.gamePtr,
        playingMovesArrPtr,
        numberOfPlayingMovesPtr,
        cantPassPtr,
      );
      m._print_playing_moves(
        playingMovesArrPtr,
        m._deref_int(numberOfPlayingMovesPtr),
      );
      m.print(`${m._deref_int(numberOfPlayingMovesPtr)} moves`);
      m._get_playable_perfect_picking_moves(
        this.gamePtr,
        playablePickingMovesArrPtr,
        numberOfPlayablePickingMovesPtr,
      );
      m._get_perfect_picking_moves(
        this.gamePtr,
        pickingMovesArrPtr,
        numberOfPickingMovesPtr,
      );
      const passProbability = m._pass_probability_from_num_moves(
        this.gamePtr,
        m._deref_int(numberOfPlayingMovesPtr),
      );
      m._print_picking_moves(
        pickingMovesArrPtr,
        m._deref_int(numberOfPickingMovesPtr),
      );
      m._print_picking_moves(
        playablePickingMovesArrPtr,
        m._deref_int(numberOfPlayablePickingMovesPtr),
      );
      m.print(`pass prob = ${passProbability}`);
      const unplayablePickProbability =
        m._pick_unplayable_domino_probability_from_moves(
          this.gamePtr,
          playablePickingMovesArrPtr,
          m._deref_int(numberOfPlayablePickingMovesPtr),
        );
      m.print(`unplayable pick prob = ${unplayablePickProbability}`);
      if (m._deref_int(cantPassPtr)) {
        m.print("cant pass");
      }
    } finally {
      this.freeAll(
        cantPassPtr,
        numberOfPlayingMovesPtr,
        playingMovesArrPtr,
        numberOfPickingMovesPtr,
        pickingMovesArrPtr,
        numberOfPlayablePickingMovesPtr,
        playablePickingMovesArrPtr,
      );
    }
  }

  bestMove(depth: number): AiSearchResult {
    this.module._reset_fallback();
    const cantPassPtr = this.module._alloc_int();
    const numberOfPlayingMovesPtr = this.module._alloc_int();
    const playingMovesArrPtr = this.module._alloc_max_move_arr();
    const movePtr = this.module._alloc_move();
    const scorePtr = this.module._alloc_float();
    const numberOfExploredNodesPtr = this.module._alloc_int();
    try {
      this.module._get_playing_moves(
        this.gamePtr,
        playingMovesArrPtr,
        numberOfPlayingMovesPtr,
        cantPassPtr,
      );
      this.module._populate_move_by_ai(
        this.gamePtr,
        movePtr,
        playingMovesArrPtr,
        this.module._deref_int(numberOfPlayingMovesPtr),
        depth,
        scorePtr,
        numberOfExploredNodesPtr,
      );
      if (this.module._get_fallback()) {
        this.module._reset_fallback();
        return { status: "aborted" };
      }
      const RIGHT = this.module._get_RIGHT();
      return {
        status: "success",
        bestMove: {
          piece: {
            left: this.module._get_left_of_move(movePtr),
            right: this.module._get_right_of_move(movePtr),
          },
          side:
            this.module._get_type_of_move(movePtr) === RIGHT
              ? "right"
              : "left",
        },
        score: this.module._deref_float(scorePtr),
        numberOfExploredNodes: this.module._deref_int(
          numberOfExploredNodesPtr,
        ),
      };
    } finally {
      this.freeAll(
        cantPassPtr,
        numberOfPlayingMovesPtr,
        playingMovesArrPtr,
        movePtr,
        scorePtr,
        numberOfExploredNodesPtr,
      );
    }
  }

  async iterativeDeepening(
    onProgress: (
      progressInfo: IterativeDeepeningProgressInfo,
    ) => void | Promise<void>,
  ): Promise<void> {
    this.module._reset_fallback();
    let currentDepth = 1;
    let lastNumberOfExploredNodes: number | undefined;
    let currentNumberOfExploredNodes = 0;
    do {
      const searchResult = this.bestMove(currentDepth);
      if (searchResult.status === "aborted") {
        await onProgress({ status: "interrupted" });
        return;
      }
      await onProgress({
        status: "ongoing",
        searchResult,
        depth: currentDepth,
      });
      currentDepth++;
      lastNumberOfExploredNodes = currentNumberOfExploredNodes;
      currentNumberOfExploredNodes = searchResult.numberOfExploredNodes;
    } while (currentNumberOfExploredNodes > (lastNumberOfExploredNodes ?? 0));
    await onProgress({ status: "finished" });
  }

  dispose(): void {
    if (this.gamePtr) {
      this.module._free_ptr(this.gamePtr);
      this.gamePtr = 0;
    }
  }

  private withScratchMove(fn: (movePtr: number) => void): void {
    const movePtr = this.module._alloc_move();
    try {
      fn(movePtr);
    } finally {
      this.freeAll(movePtr);
    }
  }

  private freeAll(...ptrs: number[]): void {
    ptrs.forEach((ptr) => {
      if (ptr) {
        this.module._free_ptr(ptr);
      }
    });
  }
}

export function createEngine(
  options: EngineOptions = {},
): Promise<DominoEngine> {
  return DominoEngine.create(options);
}
export default createEngine;
