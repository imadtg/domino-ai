import { appendFileSync } from "node:fs";
import { execFileSync } from "node:child_process";

const BUDGETS = [
  { key: "dist/index.mjs", label: "dist/index.mjs (prod browser glue)", maxBytes: 14_000 },
  { key: "dist/index.node.mjs", label: "dist/index.node.mjs (prod Node glue)", maxBytes: 15_000 },
  { key: "dist/index.wasm", label: "dist/index.wasm (shared prod WASM)", maxBytes: 55_000 },
  { key: "dist/core.js", label: "dist/core.js (prod TS facade)", maxBytes: 12_000 },
  { key: "dist/engine.js", label: "dist/engine.js (browser entry)", maxBytes: 2_000 },
  { key: "dist/engine.node.js", label: "dist/engine.node.js (Node entry)", maxBytes: 2_000 },
  { key: "dist/dev/index.mjs", label: "dist/dev/index.mjs (dev browser glue)", maxBytes: 80_000 },
  { key: "dist/dev/index.node.mjs", label: "dist/dev/index.node.mjs (dev Node glue)", maxBytes: 85_000 },
  { key: "dist/dev/index.wasm", label: "dist/dev/index.wasm (shared dev WASM)", maxBytes: 330_000 },
  { key: "__packed__", label: "Packed tarball (.tgz)", maxBytes: 200_000 },
  { key: "__unpacked__", label: "Unpacked package total", maxBytes: 600_000 },
];

function formatKB(bytes) {
  return `${(bytes / 1000).toFixed(1)} kB`;
}

const raw = execFileSync(
  "npm",
  ["pack", "--dry-run", "--ignore-scripts", "--json"],
  { encoding: "utf8" },
);
const [packInfo] = JSON.parse(raw);

const sizes = new Map();
for (const file of packInfo.files) {
  sizes.set(file.path, file.size);
}
sizes.set("__packed__", packInfo.size);
sizes.set("__unpacked__", packInfo.unpackedSize);

const failures = [];
const rows = [];

for (const budget of BUDGETS) {
  const actual = sizes.get(budget.key);
  if (typeof actual !== "number") {
    failures.push(`Missing expected package artifact: ${budget.key}`);
    rows.push({ ...budget, actual: null, ok: false });
    continue;
  }
  const ok = actual <= budget.maxBytes;
  if (!ok) {
    failures.push(
      `${budget.label}: ${formatKB(actual)} (${actual} B) exceeds limit ${formatKB(budget.maxBytes)} (${budget.maxBytes} B)`,
    );
  }
  rows.push({ ...budget, actual, ok });
}

console.log(`Package size report (${packInfo.name}@${packInfo.version}):`);
console.log(
  `  Tarball files (${packInfo.entryCount}): ${packInfo.files.map((f) => f.path).join(", ")}`,
);
for (const row of rows) {
  const status = row.ok ? "OK" : "FAIL";
  const actualStr = row.actual === null ? "MISSING" : formatKB(row.actual);
  const pct =
    row.actual === null ? "" : ` (${Math.round((row.actual / row.maxBytes) * 100)}%)`;
  console.log(
    `  [${status}] ${row.label.padEnd(36)} ${actualStr.padStart(8)} / ${formatKB(row.maxBytes)}${pct}`,
  );
}

if (process.env.GITHUB_STEP_SUMMARY) {
  const mdLines = [
    `### Package Size Report (\`${packInfo.name}@${packInfo.version}\`)`,
    "",
    "| Artifact | Size | Budget | Usage | Status |",
    "|---|---:|---:|---:|---|",
    ...rows.map((r) => {
      const actualStr = r.actual === null ? "MISSING" : formatKB(r.actual);
      const pct =
        r.actual === null ? "-" : `${Math.round((r.actual / r.maxBytes) * 100)}%`;
      return `| ${r.label} | ${actualStr} | ${formatKB(r.maxBytes)} | ${pct} | ${r.ok ? "PASS" : "FAIL"} |`;
    }),
    "",
  ];
  appendFileSync(process.env.GITHUB_STEP_SUMMARY, `${mdLines.join("\n")}\n`);
}

if (failures.length > 0) {
  console.error("\nPackage size budget exceeded:");
  for (const f of failures) {
    console.error(`  - ${f}`);
  }
  process.exit(1);
}
