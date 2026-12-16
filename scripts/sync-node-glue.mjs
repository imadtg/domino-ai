import { copyFileSync, readFileSync } from "node:fs";
import { join } from "node:path";

const [stagedDir, distDir] = process.argv.slice(2);
if (!stagedDir || !distDir) {
  console.error("Usage: node scripts/sync-node-glue.mjs <stagedDir> <distDir>");
  process.exit(1);
}

const stagedWasmPath = join(stagedDir, "index.wasm");
const distWasmPath = join(distDir, "index.wasm");

const stagedWasm = readFileSync(stagedWasmPath);
const distWasm = readFileSync(distWasmPath);

if (Buffer.compare(stagedWasm, distWasm) !== 0) {
  console.error(
    `Error: Node and browser WASM binaries diverged (${stagedWasmPath} vs ${distWasmPath}).`,
  );
  process.exit(1);
}

copyFileSync(join(stagedDir, "index.mjs"), join(distDir, "index.node.mjs"));
copyFileSync(
  join(stagedDir, "index.d.mts"),
  join(distDir, "index.node.d.mts"),
);
