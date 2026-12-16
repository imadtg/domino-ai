import { parentPort, workerData } from "node:worker_threads";

const { specifier, setup } = workerData;
const { default: createEngine } = await import(specifier);

const engine = await createEngine({ print: () => {} });
try {
  engine.initialize(setup);

  const statuses = [];
  let maxDepth = 0;

  await engine.iterativeDeepening((progress) => {
    statuses.push(progress.status);
    if (progress.status === "ongoing") {
      maxDepth = Math.max(maxDepth, progress.depth);
      if (progress.depth === 3) {
        parentPort.postMessage({
          type: "searching",
          cancelFlag: engine.cancelFlag,
        });
      }
    }
  });

  const recovered = engine.bestMove(2);
  parentPort.postMessage({
    type: "done",
    finalStatus: statuses[statuses.length - 1] ?? "none",
    maxDepth,
    cancelFlagAfter: Atomics.load(engine.cancelFlag, 0),
    recoveredStatus: recovered.status,
    recoveredNodes:
      recovered.status === "success" ? recovered.numberOfExploredNodes : 0,
  });
} finally {
  engine.dispose();
}
