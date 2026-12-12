self.onmessage = async (event) => {
  const { bundleUrl, setup } = event.data;
  try {
    const mod = await import(bundleUrl);
    const engine = await mod.createEngine({ print: () => {} });
    try {
      engine.initialize(setup);
      const events = [];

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
  } catch (err) {
    self.postMessage({
      type: "error",
      error: err instanceof Error ? err.stack || err.message : String(err),
    });
  }
};
