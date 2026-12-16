let engine = null;

self.onmessage = async (event) => {
  const {
    bundleUrl,
    setup,
    preMoves = [],
    triggerDepth = 3,
    recoveryDepth = 2,
  } = event.data;
  try {
    if (!engine) {
      const mod = await import(bundleUrl);
      engine = await mod.createEngine();
    }
    engine.initialize(setup);
    for (const move of preMoves) {
      engine.playMove(move);
    }

    const events = [];
    let signaled = false;

    await engine.iterativeDeepening((info) => {
      events.push(info);
      if (!signaled && info.status === "ongoing" && info.depth === triggerDepth) {
        signaled = true;
        self.postMessage({
          type: "searching",
          cancelFlag: engine.cancelFlag,
        });
      }
    });

    const cancelFlagAfter = Atomics.load(engine.cancelFlag, 0);
    const recovered = engine.bestMove(recoveryDepth);

    self.postMessage({
      type: "done",
      finalStatus: events[events.length - 1]?.status ?? "none",
      maxOngoingDepth: events
        .filter((e) => e.status === "ongoing")
        .reduce((max, e) => Math.max(max, e.depth), 0),
      cancelFlagAfter,
      recovered,
      recoveredStatus: recovered.status,
      recoveredNodes:
        recovered.status === "success" ? recovered.numberOfExploredNodes : 0,
    });
  } catch (err) {
    self.postMessage({
      type: "error",
      error: err instanceof Error ? err.stack || err.message : String(err),
    });
  }
};
