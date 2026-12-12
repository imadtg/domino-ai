import type {
  DominoEngine as PublicDominoEngine,
  EngineOptions,
  GameSetup,
  IterativeDeepeningProgressInfo,
} from "../index.d.ts";

// Satisfy Emscripten's -sENVIRONMENT=web,webview,worker assertion inside Bun's Worker runtime
if (
  typeof (globalThis as Record<string, unknown>).WorkerGlobalScope ===
  "undefined"
) {
  (globalThis as Record<string, unknown>).WorkerGlobalScope =
    function WorkerGlobalScope() {};
}

declare const self: Worker;

interface StartMessage {
  bundlePath: string;
  wasmPath: string;
  setup: GameSetup;
}

self.onmessage = async (event: MessageEvent<StartMessage>) => {
  const { bundlePath, wasmPath, setup } = event.data;
  const wasmBinary = await Bun.file(wasmPath).bytes();
  const mod = (await import(bundlePath)) as {
    createEngine: (options?: EngineOptions) => Promise<PublicDominoEngine>;
  };
  const engine = await mod.createEngine({
    wasmBinary,
    print: () => {},
  });
  try {
    engine.initialize(setup);
    const events: IterativeDeepeningProgressInfo[] = [];

    await engine.iterativeDeepening((info) => {
      events.push(info);
      // Once depth 3 completes, post SAB to main thread; worker immediately enters deep C search (depth 4+)
      if (info.status === "ongoing" && info.depth === 3) {
        self.postMessage({
          type: "searching",
          sharedMemory: engine.sharedMemory,
          fallbackFlagAddress: engine.fallbackFlagAddress,
        });
      }
    });

    // Verify the engine recovers cleanly after a cross-thread mid-search interrupt
    const recoveredResult = engine.bestMove(2);

    self.postMessage({
      type: "done",
      finalStatus: events[events.length - 1]?.status ?? "none",
      maxOngoingDepth: events
        .filter((e) => e.status === "ongoing")
        .reduce((max, e) => Math.max(max, e.depth), 0),
      recoveredStatus: recoveredResult.status,
      recoveredNodes:
        recoveredResult.status === "success"
          ? recoveredResult.numberOfExploredNodes
          : 0,
    });
  } finally {
    engine.dispose();
  }
};
