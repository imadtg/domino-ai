import createModule from "./index.node.mjs";
import {
  createEngineFromModule,
  type DominoEngine,
  type EngineOptions,
} from "./core.js";

export type {
  AbortedAiSearchResult,
  AiSearchResult,
  DominoEngine,
  EngineOptions,
  GameSetup,
  HandSetup,
  IterativeDeepeningProgressInfo,
  Move,
  Piece,
  Side,
  SuccessfulAiSearchResult,
} from "./core.js";

export function createEngine(
  options: EngineOptions = {},
): Promise<DominoEngine> {
  return createEngineFromModule(createModule, options);
}

export default createEngine;
