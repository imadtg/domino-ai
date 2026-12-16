import { describe, expect, test } from "bun:test";
import {
  mkdirSync,
  mkdtempSync,
  readFileSync,
  rmSync,
  symlinkSync,
  writeFileSync,
} from "node:fs";
import { tmpdir } from "node:os";
import { join, resolve } from "node:path";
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

describe("Node.js, Bun, and conditional exports", () => {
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

  test("resolves development condition to dev node entry in Node.js", async () => {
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
    expect(stdout.trim()).toEndWith("/dist/dev/engine.node.js");
  });

  test("browser bundler resolves browser-only entry with zero Node built-ins", async () => {
    const tmpDir = mkdtempSync(join(tmpdir(), "domino-ai-bundle-"));
    try {
      mkdirSync(join(tmpDir, "node_modules"), { recursive: true });
      symlinkSync(REPO_ROOT, join(tmpDir, "node_modules", "domino-ai"), "dir");

      const entry = join(tmpDir, "entry.ts");
      writeFileSync(
        entry,
        [
          'import createProd from "domino-ai";',
          'import createDev from "domino-ai/debug";',
          "export { createProd, createDev };",
        ].join("\n"),
      );

      const browserBuild = await Bun.build({
        entrypoints: [entry],
        target: "browser",
        format: "esm",
      });
      expect(browserBuild.success).toBe(true);
      const browserCode = await browserBuild.outputs[0].text();

      for (const forbidden of [
        "node:fs",
        "node:module",
        "node:path",
        "node:url",
        "createRequire",
      ]) {
        expect(browserCode).not.toContain(forbidden);
      }

      const nodeBuild = await Bun.build({
        entrypoints: [entry],
        target: "node",
        format: "esm",
      });
      expect(nodeBuild.success).toBe(true);
      const nodeCode = await nodeBuild.outputs[0].text();
      expect(nodeCode).toContain("node:fs");
      expect(nodeCode).toContain("node:module");

      // Also double-check raw browser Emscripten glue files on disk
      for (const rel of ["dist/index.mjs", "dist/dev/index.mjs"]) {
        const raw = readFileSync(resolve(REPO_ROOT, rel), "utf8");
        expect(raw).not.toContain("node:fs");
        expect(raw).not.toContain("node:module");
        expect(raw).not.toContain("createRequire");
      }
    } finally {
      rmSync(tmpDir, { recursive: true, force: true });
    }
  });
});
