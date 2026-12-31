// Optional release check: Node + @anomaly/tear. No device or Gateway access.
// Exercise the real Python encoder against the C parser in the offline demo.
import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { readFileSync } from "node:fs";
import { createRequire } from "node:module";
import { join } from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";

const root = fileURLToPath(new URL("../../", import.meta.url));
const require = createRequire(process.env.TEAR_ROOT
  ? join(process.env.TEAR_ROOT, "package.json") : import.meta.url);
const { gen, property } = await import(pathToFileURL(require.resolve("@anomaly/tear/pbt")));
const { propTest } = await import(pathToFileURL(require.resolve("@anomaly/tear/pbt/node")));
const demo = readFileSync(join(root, "assets/harbour-shift.html"), "utf8");
const code = new WebAssembly.Module(Buffer.from(demo.match(/atob\("([\w+/=]+)"\)/)[1], "base64"));

const encode = String.raw`
import sys
from harbour import Roster
count, running, tokens, page = map(int, sys.argv[1:])
threads = [dict(key=f"private:{n}", agentId="worker", label="Check café; radar| " + str(n),
                status="running" if n < running else "queued", hasActiveRun=True,
                totalTokens=tokens, totalTokensFresh=True, contextTokens=128000)
           for n in range(count)]
roster = Roster(titles=True)
roster.page, roster.next_page = page, 1800000040000
print(roster.project(dict(sessions=threads, count=count, totalCount=count, ts=1800000000000)))
`;

propTest("LCD accepts fresh host pages exactly once and rejects expired data", {maxRuns: 40},
  property(gen.int(0, 200), gen.int(0, 200), gen.int(0, 999999999), gen.int(0, 33),
    (count, jobs, tokens, page) => {
      const running = Math.min(count, jobs);
      const wire = execFileSync("python3", ["-B", "-c", encode, count, running, tokens, page].map(String),
        {cwd: join(root, "tools"), encoding: "utf8"}).trim();
      assert.ok(Buffer.byteLength(wire) <= 512);
      assert.doesNotMatch(wire, /private/i);
      const offset = page * 6 < count ? page * 6 : 0;
      const [header, ...rows] = wire.split(";");
      assert.equal(header, ["HS1", 1800000000000, running, count - running, offset].join("|"));
      assert.equal(rows.length, Math.min(6, count - offset));

      const lcd = new WebAssembly.Instance(code).exports;
      const input = new Uint8Array(lcd.memory.buffer, lcd.buffer(), 513);
      input.set(new TextEncoder().encode(wire + "\0"));
      lcd.link(1);
      assert.equal(lcd.sample(0, 1800000045000), 0);
      assert.equal(lcd.sample(1, 1800000000000), 1);
      assert.equal(lcd.sample(2, 1800000000001), 0);
    }));
