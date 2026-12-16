import { describe, expect, test } from "bun:test";
import { resolve } from "node:path";
import createEngine, {
  type GameSetup,
  type IterativeDeepeningProgressInfo,
} from "domino-ai";
import createDebugEngine from "domino-ai/debug";

const REPO_ROOT = resolve(import.meta.dir, "..");

const OPENING_SETUP: GameSetup = {
  turn: 0,
  hands: [
    {
      count: 7,
      knownPieces: [
        { left: 6, right: 6 },
        { left: 6, right: 5 },
        { left: 5, right: 4 },
        { left: 4, right: 3 },
        { left: 3, right: 2 },
        { left: 2, right: 1 },
        { left: 1, right: 0 },
      ],
    },
    { count: 7 },
  ],
};

describe("Node.js and Bun runtime support", () => {
  test("works directly in Bun via package exports (prod + debug)", async () => {
    for (const factory of [createEngine, createDebugEngine]) {
      const engine = await factory({ print: () => {} });
      try {
        expect(engine.numberOfPlayers).toBe(2);
        expect(engine.pips).toBe(7);
        expect(engine.cancelFlag).toBeInstanceOf(Int32Array);
        expect(engine.cancelFlag.buffer).toBeInstanceOf(SharedArrayBuffer);

        engine.initialize(OPENING_SETUP);
        const r = engine.bestMove(2);
        expect(r.status).toBe("success");
        if (r.status !== "success") {
          throw new Error("Expected success");
        }
        expect(r.numberOfExploredNodes).toBeGreaterThan(0);

        const events: IterativeDeepeningProgressInfo[] = [];
        await engine.iterativeDeepening((info) => {
          events.push(info);
          if (info.status === "ongoing" && info.depth === 2) {
            engine.cancelSearch();
          }
        });
        expect(events[events.length - 1]?.status).toBe("interrupted");
        expect(Atomics.load(engine.cancelFlag, 0)).toBe(0);

        engine.playMove(r.bestMove);
        expect(engine.turn).toBe(1);
        expect(engine.handSize(0)).toBe(6);
      } finally {
        engine.dispose();
      }
    }
  });

  test("works in Node.js (prod + debug + worker_threads cross-thread cancel)", async () => {
    const proc = Bun.spawn(["node", resolve(REPO_ROOT, "tests/node-smoke.mjs")], {
      cwd: REPO_ROOT,
      stdout: "pipe",
      stderr: "pipe",
    });
    const [stdout, stderr, exitCode] = await Promise.all([
      new Response(proc.stdout).text(),
      new Response(proc.stderr).text(),
      proc.exited,
    ]);
    if (exitCode !== 0) {
      throw new Error(
        `Node smoke test failed (exit ${exitCode}):\n${stdout}\n${stderr}`,
      );
    }
  }, 30_000);

  test("resolves development condition to dev entry in Node.js", async () => {
    const proc = Bun.spawn(
      [
        "node",
        "--conditions=development",
        "-e",
        'console.log(import.meta.resolve("domino-ai"))',
      ],
      {
        cwd: REPO_ROOT,
        stdout: "pipe",
        stderr: "pipe",
      },
    );
    const [stdout, stderr, exitCode] = await Promise.all([
      new Response(proc.stdout).text(),
      new Response(proc.stderr).text(),
      proc.exited,
    ]);
    expect(exitCode, stderr).toBe(0);
    expect(stdout.trim()).toEndWith("/dist/dev/engine.js");
  });
});
