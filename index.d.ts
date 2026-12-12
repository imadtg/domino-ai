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
  wasmBinary?: ArrayBuffer | Uint8Array;
}

export class DominoEngine {
  private constructor();
  static create(options?: EngineOptions): Promise<DominoEngine>;

  get sharedMemory(): SharedArrayBuffer;
  get fallbackFlagAddress(): number;
  get numberOfPlayers(): number;
  get pips(): number;
  get selfPlayer(): number;
  get boneyardIndex(): number;
  get turn(): number;
  get isOver(): boolean;

  handSize(player: number): number;
  cancelSearch(): void;
  initialize(setup: GameSetup, knownPlayer?: number): void;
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

export function createEngine(options?: EngineOptions): Promise<DominoEngine>;
export default createEngine;
