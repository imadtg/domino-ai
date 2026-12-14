import createModule from "./index.mjs";
import { bindEngine } from "./engine.ts";

export type {
  Piece,
  Side,
  Move,
  HandSetup,
  GameSetup,
  SuccessfulAiSearchResult,
  AbortedAiSearchResult,
  AiSearchResult,
  IterativeDeepeningProgressInfo,
  EngineOptions,
} from "./engine.ts";

export const { DominoEngine, createEngine } = bindEngine(createModule);
export default createEngine;
