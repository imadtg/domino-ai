import type {
  CreateModuleFn,
  DominoAiModule,
  DominoModuleOptions,
} from "./wasm-types.ts";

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

export class DominoEngineBase {
  private module: DominoAiModule;
  private gamePtr: number;
  private fallbackAddr: number;
  private stateVersion = 0;

  protected constructor(module: DominoAiModule) {
    this.module = module;
    this.module._init_fact();
    this.fallbackAddr = this.module._get_fallback_ptr();
    this.gamePtr = this.allocGame();
  }

  private allocGame(): number {
    const gamePtr = this.module._alloc_game();
    if (!gamePtr) {
      throw new Error("domino-ai: failed to allocate game state");
    }
    this.module._init_game(gamePtr);
    return gamePtr;
  }

  private requireGamePtr(): number {
    if (!this.gamePtr) {
      throw new Error("domino-ai: engine has been disposed");
    }
    return this.gamePtr;
  }

  private assertNonZero(...ptrs: number[]): void {
    for (const ptr of ptrs) {
      if (!ptr) {
        throw new Error("domino-ai: failed to allocate WASM scratch memory");
      }
    }
  }

  private assertPiece(piece: Piece): void {
    const pips = this.module._get_pips();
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

  private assertPlayerIndex(
    player: number,
    label: string,
    maxInclusive = this.module._get_number_of_players() - 1,
  ): void {
    if (!Number.isInteger(player) || player < 0 || player > maxInclusive) {
      throw new Error(
        `domino-ai: ${label} must be an integer in [0, ${maxInclusive}], received ${player}`,
      );
    }
  }

  get sharedMemory(): SharedArrayBuffer {
    return this.module.wasmMemory.buffer;
  }

  // byte address of the cancellation flag inside shared memory, for cross-thread Atomics.store
  get fallbackFlagAddress(): number {
    return this.fallbackAddr;
  }

  get numberOfPlayers(): number {
    return this.module._get_number_of_players();
  }

  get pips(): number {
    return this.module._get_pips();
  }

  get selfPlayer(): number {
    return this.module._get_self();
  }

  get boneyardIndex(): number {
    return this.module._get_boneyard();
  }

  get turn(): number {
    return this.module._get_turn(this.requireGamePtr());
  }

  get isOver(): boolean {
    return this.module._over(this.requireGamePtr()) !== 0;
  }

  handSize(player: number): number {
    const gamePtr = this.requireGamePtr();
    this.assertPlayerIndex(player, "player", this.module._get_boneyard());
    return this.module._get_hand_size(gamePtr, player);
  }

  cancelSearch(): void {
    const flag = new Int32Array(this.sharedMemory);
    Atomics.store(flag, this.fallbackAddr >>> 2, 1);
  }

  initialize(setup: GameSetup, knownPlayer?: number): void {
    const prevGamePtr = this.requireGamePtr();
    const m = this.module;
    const np = m._get_number_of_players();
    const pips = m._get_pips();
    const dcount = (pips * (pips + 1)) / 2;

    if (setup.hands.length !== np) {
      throw new Error(
        `domino-ai: expected ${np} player hands, received ${setup.hands.length}`,
      );
    }
    const self = knownPlayer ?? m._get_self();
    this.assertPlayerIndex(self, "knownPlayer");
    this.assertPlayerIndex(setup.turn, "setup.turn");

    const allHands = [...setup.hands, setup.boneyard];
    const seenCertain = new Set<number>();
    let totalCount = 0;
    for (let i = 0; i < allHands.length; i++) {
      const { count, pieces } = allHands[i];
      if (!Number.isInteger(count) || count < 0 || count > dcount) {
        throw new Error(
          `domino-ai: hand count must be an integer in [0, ${dcount}], received ${count}`,
        );
      }
      totalCount += count;
      let certainCount = 0;
      for (const { piece, presence } of pieces) {
        this.assertPiece(piece);
        if (presence === "certain") {
          certainCount++;
          const key =
            Math.min(piece.left, piece.right) * pips +
            Math.max(piece.left, piece.right);
          if (seenCertain.has(key)) {
            throw new Error(
              `domino-ai: duplicate certain piece [${piece.left}|${piece.right}] in setup`,
            );
          }
          seenCertain.add(key);
        }
      }
      if (certainCount > count) {
        throw new Error(
          `domino-ai: hand ${i} has ${certainCount} certain pieces but count is ${count}`,
        );
      }
    }
    if (totalCount > dcount) {
      throw new Error(
        `domino-ai: total hand counts (${totalCount}) exceed domino set size (${dcount})`,
      );
    }

    // build the replacement game completely before releasing the prior one
    const nextGamePtr = this.allocGame();
    try {
      allHands.forEach(({ count }, playerIndex) =>
        m._set_hand_size(nextGamePtr, playerIndex, count),
      );
      const hands = m._get_hands(nextGamePtr);
      for (const { piece, presence } of setup.hands[self].pieces) {
        if (presence === "certain") {
          m._collapse_piece(self, hands, piece.left, piece.right);
        }
      }
      for (let player = 0; player < setup.hands.length; player++) {
        if (player === self) continue;
        for (const { piece, presence } of setup.hands[player].pieces) {
          if (presence === "certain") {
            m._collapse_piece(player, hands, piece.left, piece.right);
          } else {
            // possible piece outside self's hand: mark absent from self
            m._absent_piece(self, hands, piece.left, piece.right);
          }
        }
      }
      const boneyard = m._get_boneyard();
      for (const { piece, presence } of setup.boneyard.pieces) {
        if (presence === "certain") {
          m._collapse_piece(boneyard, hands, piece.left, piece.right);
        } else {
          // possible piece in boneyard: mark absent from self, matching opponent possible pieces
          m._absent_piece(self, hands, piece.left, piece.right);
        }
      }
      m._emit_collapse(hands);
      m._set_turn(nextGamePtr, setup.turn);
    } catch (err) {
      m._free_game(nextGamePtr);
      throw err;
    }

    m._free_game(prevGamePtr);
    this.gamePtr = nextGamePtr;
    this.stateVersion++;
  }

  playMove(move: Move): void {
    const gamePtr = this.requireGamePtr();
    this.assertPiece(move.piece);
    this.withScratchMove((movePtr) => {
      const LEFT = this.module._get_LEFT();
      const RIGHT = this.module._get_RIGHT();
      this.module._populate_move_from_components(
        movePtr,
        move.side === "right" ? RIGHT : LEFT,
        move.piece.left,
        move.piece.right,
      );
      this.module._play_move_by_pointer(gamePtr, movePtr);
    });
    this.stateVersion++;
  }

  pass(): void {
    this.module._pass(this.requireGamePtr());
    this.stateVersion++;
  }

  perfectPick(piece: Piece): void {
    const gamePtr = this.requireGamePtr();
    this.assertPiece(piece);
    this.withScratchMove((movePtr) => {
      const PERFECT_PICK = this.module._get_PERFECT_PICK();
      this.module._populate_move_from_components(
        movePtr,
        PERFECT_PICK,
        piece.left,
        piece.right,
      );
      this.module._perfect_pick_by_pointer(gamePtr, movePtr);
    });
    this.stateVersion++;
  }

  imperfectPick(count: number): void {
    const gamePtr = this.requireGamePtr();
    const boneyardSize = this.module._get_hand_size(
      gamePtr,
      this.module._get_boneyard(),
    );
    if (!Number.isInteger(count) || count < 1 || count > boneyardSize) {
      throw new Error(
        `domino-ai: imperfectPick count must be an integer in [1, ${boneyardSize}], received ${count}`,
      );
    }
    this.withScratchMove((movePtr) => {
      this.module._populate_imperfect_picking_move(movePtr, count);
      this.module._imperfect_pick_by_pointer(gamePtr, movePtr);
    });
    this.stateVersion++;
  }

  debugPrint(): void {
    const gamePtr = this.requireGamePtr();
    const m = this.module;
    const cantPassPtr = m._alloc_int();
    const numberOfPlayingMovesPtr = m._alloc_int();
    const playingMovesArrPtr = m._alloc_max_move_arr();
    const numberOfPickingMovesPtr = m._alloc_int();
    const pickingMovesArrPtr = m._alloc_max_move_arr();
    const numberOfPlayablePickingMovesPtr = m._alloc_int();
    const playablePickingMovesArrPtr = m._alloc_max_move_arr();
    try {
      this.assertNonZero(
        cantPassPtr,
        numberOfPlayingMovesPtr,
        playingMovesArrPtr,
        numberOfPickingMovesPtr,
        pickingMovesArrPtr,
        numberOfPlayablePickingMovesPtr,
        playablePickingMovesArrPtr,
      );
      m._print_game(gamePtr);
      m._get_playing_moves(
        gamePtr,
        playingMovesArrPtr,
        numberOfPlayingMovesPtr,
        cantPassPtr,
      );
      const numberOfPlayingMoves = m._deref_int(numberOfPlayingMovesPtr);
      m._print_playing_moves(playingMovesArrPtr, numberOfPlayingMoves);
      m.print(`${numberOfPlayingMoves} moves`);
      m._get_playable_perfect_picking_moves(
        gamePtr,
        playablePickingMovesArrPtr,
        numberOfPlayablePickingMovesPtr,
      );
      m._get_perfect_picking_moves(
        gamePtr,
        pickingMovesArrPtr,
        numberOfPickingMovesPtr,
      );
      const numberOfPickingMoves = m._deref_int(numberOfPickingMovesPtr);
      const numberOfPlayablePickingMoves = m._deref_int(
        numberOfPlayablePickingMovesPtr,
      );
      const passProbability = m._pass_probability_from_num_moves(
        gamePtr,
        numberOfPlayingMoves,
      );
      m._print_picking_moves(pickingMovesArrPtr, numberOfPickingMoves);
      m._print_picking_moves(
        playablePickingMovesArrPtr,
        numberOfPlayablePickingMoves,
      );
      m.print(`pass prob = ${passProbability}`);
      const unplayablePickProbability =
        m._pick_unplayable_domino_probability_from_moves(
          gamePtr,
          playablePickingMovesArrPtr,
          numberOfPlayablePickingMoves,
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

  // clears any prior cancellation flag before starting a fresh single-depth search
  bestMove(depth: number): AiSearchResult {
    this.requireGamePtr();
    this.module._reset_fallback();
    return this.searchDepth(depth);
  }

  private searchDepth(depth: number): AiSearchResult {
    const gamePtr = this.requireGamePtr();
    if (!Number.isInteger(depth) || depth < 1) {
      throw new Error(
        `domino-ai: depth must be a positive integer, received ${depth}`,
      );
    }
    const m = this.module;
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
      this.assertNonZero(
        cantPassPtr,
        numberOfPlayingMovesPtr,
        playingMovesArrPtr,
        movePtr,
        scorePtr,
        numberOfExploredNodesPtr,
      );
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
        depth,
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

  // clears any prior cancellation flag at start; throws if no legal playing moves exist
  async iterativeDeepening(
    onProgress: (
      progressInfo: IterativeDeepeningProgressInfo,
    ) => void | Promise<void>,
  ): Promise<void> {
    this.requireGamePtr();
    const startVersion = this.stateVersion;
    this.module._reset_fallback();
    let currentDepth = 1;
    let lastNumberOfExploredNodes = 0;
    let currentNumberOfExploredNodes = 0;
    do {
      const searchResult = this.searchDepth(currentDepth);
      if (searchResult.status === "aborted") {
        await onProgress({ status: "interrupted" });
        return;
      }
      await onProgress({
        status: "ongoing",
        searchResult,
        depth: currentDepth,
      });
      if (this.module._get_fallback()) {
        this.module._reset_fallback();
        await onProgress({ status: "interrupted" });
        return;
      }
      if (this.stateVersion !== startVersion) {
        await onProgress({ status: "interrupted" });
        return;
      }
      currentDepth++;
      lastNumberOfExploredNodes = currentNumberOfExploredNodes;
      currentNumberOfExploredNodes = searchResult.numberOfExploredNodes;
    } while (currentNumberOfExploredNodes > lastNumberOfExploredNodes);
    await onProgress({ status: "finished" });
  }

  dispose(): void {
    if (this.gamePtr) {
      this.module._free_game(this.gamePtr);
      this.gamePtr = 0;
      this.stateVersion++;
    }
  }

  private withScratchMove(fn: (movePtr: number) => void): void {
    const movePtr = this.module._alloc_move();
    if (!movePtr) {
      throw new Error("domino-ai: failed to allocate move");
    }
    try {
      fn(movePtr);
    } finally {
      this.freeAll(movePtr);
    }
  }

  private freeAll(...ptrs: number[]): void {
    for (const ptr of ptrs) {
      if (ptr) {
        this.module._free_ptr(ptr);
      }
    }
  }
}

export function bindEngine(createModule: CreateModuleFn) {
  class DominoEngine extends DominoEngineBase {
    static async create(options: EngineOptions = {}): Promise<DominoEngine> {
      const moduleOptions: DominoModuleOptions = {
        print: options.print ?? DEFAULT_PRINT,
      };
      if (options.printErr !== undefined) {
        moduleOptions.printErr = options.printErr;
      }
      if (options.locateFile !== undefined) {
        moduleOptions.locateFile = options.locateFile;
      }
      const module = await createModule(moduleOptions);
      return new DominoEngine(module);
    }
  }

  function createEngine(options: EngineOptions = {}): Promise<DominoEngine> {
    return DominoEngine.create(options);
  }

  return { DominoEngine, createEngine };
}
