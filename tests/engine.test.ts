import { describe, expect, test } from "bun:test";
import { mkdtempSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { extname, join, resolve } from "node:path";

const REPO_ROOT = resolve(import.meta.dir, "..");

const BUNDLES = [
  {
    name: "prod (dist/engine.js)",
    enginePath: resolve(REPO_ROOT, "dist/engine.js"),
    gluePath: resolve(REPO_ROOT, "dist/index.mjs"),
    wasmPath: resolve(REPO_ROOT, "dist/index.wasm"),
  },
  {
    name: "dev (dist/dev/engine.js)",
    enginePath: resolve(REPO_ROOT, "dist/dev/engine.js"),
    gluePath: resolve(REPO_ROOT, "dist/dev/index.mjs"),
    wasmPath: resolve(REPO_ROOT, "dist/dev/index.wasm"),
  },
] as const;

interface BrowserCaseResult {
  bundle: string;
  name: string;
  passed: boolean;
  error?: string;
  durationMs: number;
}

interface BrowserSuitePayload {
  results: BrowserCaseResult[];
  fatalError: string | null;
}

function findChromeBinary(): string {
  const candidates = [
    process.env.CHROME_BIN,
    "google-chrome",
    "google-chrome-stable",
    "chromium",
    "chromium-browser",
  ].filter((c): c is string => Boolean(c));

  for (const candidate of candidates) {
    const resolved = Bun.which(candidate);
    if (resolved) return resolved;
  }
  throw new Error(
    `No Chromium/Chrome binary found (checked: ${candidates.join(", ")})`,
  );
}

function contentTypeFor(filePath: string): string {
  switch (extname(filePath)) {
    case ".mjs":
    case ".js":
      return "application/javascript; charset=utf-8";
    case ".wasm":
      return "application/wasm";
    case ".html":
      return "text/html; charset=utf-8";
    default:
      return "application/octet-stream";
  }
}

describe("Browser packaging & bundler safety", () => {
  for (const bundle of BUNDLES) {
    test(`${bundle.name} contains no Node built-in imports and bundles for browser`, async () => {
      const glueSource = await Bun.file(bundle.gluePath).text();
      const engineSource = await Bun.file(bundle.enginePath).text();
      for (const source of [glueSource, engineSource]) {
        expect(source).not.toContain("node:module");
        expect(source).not.toContain("node:fs");
        expect(source).not.toContain("createRequire");
        expect(source).not.toContain('require("fs")');
        expect(source).not.toContain("require('fs')");
      }

      // Smoke-test bundling the shipped facade + Emscripten glue for a browser target
      const outDir = mkdtempSync(join(tmpdir(), "domino-ai-bundle-check-"));
      try {
        const buildResult = await Bun.build({
          entrypoints: [bundle.enginePath],
          outdir: outDir,
          target: "browser",
          format: "esm",
        });
        expect(buildResult.success).toBe(true);
      } finally {
        rmSync(outDir, { recursive: true, force: true });
      }
    });
  }
});

describe("DominoEngine real-browser & Web Worker suite (prod + dev)", () => {
  test("passes E2E lifecycle, golden snapshots, and cross-thread cancel tests in headless Chromium with COOP/COEP", async () => {
    const chromeBin = findChromeBinary();
    const userDataDir = mkdtempSync(join(tmpdir(), "domino-ai-chrome-"));

    let resolveResults!: (payload: BrowserSuitePayload) => void;
    const resultsPromise = new Promise<BrowserSuitePayload>((res) => {
      resolveResults = res;
    });

    const isolationHeaders = {
      "Cross-Origin-Opener-Policy": "same-origin",
      "Cross-Origin-Embedder-Policy": "require-corp",
    };

    const server = Bun.serve({
      hostname: "127.0.0.1",
      port: 0,
      async fetch(req) {
        const url = new URL(req.url);
        if (url.pathname === "/results" && req.method === "POST") {
          const payload = (await req.json()) as BrowserSuitePayload;
          resolveResults(payload);
          return new Response("ok", { headers: isolationHeaders });
        }
        if (url.pathname === "/test.html") {
          return new Response(
            `<!doctype html><meta charset="utf-8"><script type="module" src="/tests/browser-suite.mjs"></script>`,
            {
              headers: {
                ...isolationHeaders,
                "content-type": "text/html; charset=utf-8",
              },
            },
          );
        }
        if (
          url.pathname.startsWith("/dist/") ||
          url.pathname.startsWith("/tests/")
        ) {
          const diskPath = resolve(REPO_ROOT, `.${url.pathname}`);
          if (!diskPath.startsWith(REPO_ROOT)) {
            return new Response("forbidden", { status: 403 });
          }
          const file = Bun.file(diskPath);
          if (!(await file.exists())) {
            return new Response("not found", { status: 404 });
          }
          return new Response(file, {
            headers: {
              ...isolationHeaders,
              "content-type": contentTypeFor(diskPath),
            },
          });
        }
        return new Response("not found", { status: 404 });
      },
    });

    const chromeArgs = [
      chromeBin,
      "--headless=new",
      ...(process.platform === "linux" ? ["--ozone-platform=headless"] : []),
      "--no-sandbox",
      "--disable-gpu",
      "--disable-dev-shm-usage",
      "--no-first-run",
      "--disable-extensions",
      "--disable-background-networking",
      `--user-data-dir=${userDataDir}`,
      `http://127.0.0.1:${server.port}/test.html`,
    ];
    const proc = Bun.spawn(chromeArgs, { stdout: "pipe", stderr: "pipe" });
    const stderrPromise = new Response(proc.stderr).text();

    try {
      const payload = await Promise.race([
        resultsPromise,
        new Promise<never>((_, reject) =>
          setTimeout(async () => {
            proc.kill();
            const stderr = (await stderrPromise).trim();
            reject(
              new Error(
                `Headless Chromium test suite timed out${stderr ? `\n\nChrome stderr:\n${stderr}` : ""}`,
              ),
            );
          }, 30_000),
        ),
      ]);

      expect(payload.fatalError).toBeNull();
      expect(payload.results.length).toBeGreaterThan(0);
      expect(payload.results.length % BUNDLES.length).toBe(0);

      const failures = payload.results.filter((r) => !r.passed);
      if (failures.length > 0) {
        const report = failures
          .map((f) => `[${f.bundle}] ${f.name}\n${f.error}`)
          .join("\n\n");
        throw new Error(`Browser WASM tests failed:\n\n${report}`);
      }
    } finally {
      proc.kill();
      await proc.exited;
      server.stop(true);
      rmSync(userDataDir, { recursive: true, force: true });
    }
  }, 45_000);
});
