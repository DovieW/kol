import test from "node:test";
import assert from "node:assert/strict";
import {
  createBatch,
  resolveRoute,
  retention,
  wave,
  segments,
  retryRateLimit,
} from "./dist/index.js";
test("bounded overlapping audio, partial tail, no duplicate final flush", async () => {
  const seen = [],
    out = [];
  const b = createBatch({
    chunkSeconds: 2,
    overlapSeconds: 1,
    transcribe: async (data) => {
      seen.push(data.length);
      return seen.length === 1 ? "one two three" : "One two, three four";
    },
    text: (t) => out.push(t),
    fail: assert.fail,
  });
  b.write(new Int16Array(49500).fill(400));
  b.flush();
  await b.finish();
  await b.finish();
  assert.deepEqual(seen, [48000, 25500]);
  assert.deepEqual(out, ["one two three", "four"]);
  assert.equal(wave(new Int16Array(1)).byteLength, 24044);
});
test("cancellation and ambiguous requests", async () => {
  const b = createBatch({
    chunkSeconds: 2,
    overlapSeconds: 0,
    transcribe: assert.fail,
    text: assert.fail,
    fail: assert.fail,
  });
  b.write(new Int16Array(48000).fill(80));
  b.abort();
  await b.finish();
  let calls = 0;
  await assert.rejects(
    retryRateLimit(
      async () => {
        calls++;
        throw Error("unknown");
      },
      () => false,
      4,
      assert.fail,
    ),
  );
  assert.equal(calls, 1);
});
test("exact account, engine and history only", () => {
  const route = { engine: "kol", account: "A", model: "m", library: "kol" };
  for (const k of Object.keys(route))
    assert.equal(resolveRoute(route, [{ ...route, [k]: "other" }]), undefined);
  assert.equal(retention("dictation").audio, true);
  assert.equal(retention("voice").audio, false);
  assert.equal(segments([{ text: "hi", start: 1 }], 2)[0].start, 3);
});

test("a final reply consisting only of overlap is not emitted again", async () => {
  const out = [];
  let n = 0;
  const session = createBatch({
    chunkSeconds: 2,
    overlapSeconds: 1,
    minWords: 2,
    transcribe: async () => (n++ ? "Two three." : "One two three"),
    text: (t) => out.push(t),
    fail: assert.fail,
  });
  session.write(new Int16Array(50000).fill(400));
  await session.finish();
  assert.equal(n, 2);
  assert.deepEqual(out, ["One two three"]);
});
