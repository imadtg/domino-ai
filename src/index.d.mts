import type { DominoAiModule, DominoModuleOptions } from "./wasm-types.ts";

export default function createModule(
  options?: DominoModuleOptions,
): Promise<DominoAiModule>;
