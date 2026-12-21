export const sampleRate = 24000;
export const speechCatalog = {
  openai: { batch: ["gpt-transcribe"], live: ["gpt-live-transcribe"] },
  groq: { batch: ["whisper-large-v3-turbo", "whisper-large-v3"], live: [] },
  assemblyai: { batch: [], live: ["assemblyai-stt-3-7-realtime"] },
  deepgram: { batch: [], live: ["nova-3"] },
  elevenlabs: { batch: [], live: ["scribe_v3_live"] },
} as const;
export type Workflow = "meeting" | "dictation" | "voice" | "file";
export type Route = {
  engine: "kol" | "embedded";
  account: string;
  model: string;
  library: "kol" | "local";
};
export function resolveRoute(selected: Route, available: readonly Route[]) {
  return available.find(
    (r) =>
      r.engine === selected.engine &&
      r.account === selected.account &&
      r.model === selected.model &&
      r.library === selected.library,
  );
}
export function retention(kind: Workflow) {
  return { save: true, audio: kind === "dictation", days: 0, maxMiB: 0 };
}
export function voiced(samples: Int16Array) {
  let energy = 0;
  for (const sample of samples) energy += sample * sample;
  return samples.length > 0 && energy > 350 * samples.length;
}
export function wave(samples: Int16Array) {
  const size = Math.max(sampleRate, samples.byteLength);
  const bytes = new ArrayBuffer(44 + size),
    header = new DataView(bytes);
  const label = (at: number, s: string) =>
    new Uint8Array(bytes, at, s.length).set(new TextEncoder().encode(s));
  label(0, "RIFF");
  header.setUint32(4, size + 36, true);
  label(8, "WAVEfmt ");
  header.setUint32(16, 16, true);
  header.setUint16(20, 1, true);
  header.setUint16(22, 1, true);
  header.setUint32(24, sampleRate, true);
  header.setUint32(28, sampleRate * 2, true);
  header.setUint16(32, 2, true);
  header.setUint16(34, 16, true);
  label(36, "data");
  header.setUint32(40, size, true);
  new Int16Array(bytes, 44).set(samples);
  return bytes;
}
export function mergeOverlap(
  previous: string,
  current: string,
  seconds: number,
  minWords = 3,
) {
  if (!previous || !seconds) return current;
  const words = (t: string) =>
    Array.from(t.matchAll(/[\p{L}\p{N}]+(?:['’][\p{L}\p{N}]+)*/gu));
  const a = words(previous),
    b = words(current);
  const limit = Math.min(a.length, b.length, Math.ceil(seconds * 5));
  if (limit < Math.max(1, minWords)) return current;
  // Longest suffix of the previous chunk matching a prefix of this one.
  // The separator cannot match a word, even when the entire reply repeats.
  const matches = [...b.slice(0, limit), null, ...a.slice(-limit)].map((word) =>
    word?.[0].toLowerCase(),
  );
  const lengths = new Uint32Array(matches.length);
  for (let i = 1; i < matches.length; i++) {
    let n = lengths[i - 1]!;
    while (n && matches[n] !== matches[i]) n = lengths[n - 1]!;
    if (matches[n] === matches[i]) lengths[i] = n + 1;
  }
  const shared = lengths[lengths.length - 1]!;
  if (shared < Math.max(1, minWords)) return current;
  return shared === b.length ? "" : current.slice(b[shared]!.index);
}
export type BatchOptions = {
  chunkSeconds: number;
  overlapSeconds: number;
  minWords?: number;
  signal?: AbortSignal;
  transcribe: (pcm: Int16Array, signal: AbortSignal) => Promise<string>;
  text: (value: string, at: number) => void;
  fail: (error: unknown) => void;
};
export function createBatch(opts: BatchOptions) {
  const { chunkSeconds: seconds, overlapSeconds: overlap } = opts;
  if (
    !Number.isInteger(seconds) ||
    seconds < 2 ||
    seconds > 480 ||
    !Number.isInteger(overlap * 2) ||
    overlap < 0 ||
    overlap > 5 ||
    overlap >= seconds
  )
    throw Error("Invalid batch window");
  const pcm = new Int16Array(sampleRate * seconds),
    cancel = new AbortController();
  const signal = opts.signal
    ? AbortSignal.any([opts.signal, cancel.signal])
    : cancel.signal;
  let offset = 0,
    retained = 0,
    pending = 0,
    last = "",
    first = 0,
    queue = Promise.resolve(),
    ended = false;
  function abort() {
    cancel.abort();
    pcm.fill(0);
    ended = true;
  }
  function fail(error: unknown) {
    if (!signal.aborted) {
      abort();
      opts.fail(error);
    }
  }
  function flush() {
    if (ended || signal.aborted || offset <= retained) return;
    if (!voiced(pcm.subarray(retained, offset))) {
      offset = retained = 0;
      last = "";
      return;
    }
    if (pending >= (seconds > 60 ? 2 : 4)) {
      fail(Error("Transcription fell behind"));
      return;
    }
    const data = pcm.slice(0, offset),
      at = first,
      carry = retained;
    retained = Math.min(offset - retained, sampleRate * overlap);
    pcm.copyWithin(0, offset - retained, offset);
    offset = retained;
    pending++;
    queue = queue
      .then(async () => {
        if (signal.aborted) return;
        const text = (await opts.transcribe(data, signal)).trim();
        if (signal.aborted) return;
        const fresh = mergeOverlap(
          last,
          text,
          carry / sampleRate,
          opts.minWords,
        );
        if (fresh) opts.text(fresh, at);
        last = text;
      })
      .catch(fail)
      .finally(() => {
        pending--;
        data.fill(0);
      });
  }
  function write(samples: Int16Array) {
    for (let pos = 0; pos < samples.length && !ended && !signal.aborted;) {
      if (offset === retained) first = Date.now() - Math.round(retained / 24);
      const count = Math.min(samples.length - pos, pcm.length - offset);
      pcm.set(samples.subarray(pos, pos + count), offset);
      pos += count;
      offset += count;
      if (offset === pcm.length) flush();
    }
  }
  return {
    write,
    flush,
    abort,
    async finish() {
      flush();
      ended = true;
      await queue;
      pcm.fill(0);
    },
  };
}
export type TimedSegment = {
  text: string;
  start: number | null;
  end: number | null;
  speaker: string | null;
};
export function segments(value: unknown, offsetSeconds = 0): TimedSegment[] {
  if (!Array.isArray(value)) return [];
  return value.flatMap((s: unknown) => {
    if (
      !s ||
      typeof s !== "object" ||
      !("text" in s) ||
      typeof s.text !== "string"
    )
      return [];
    const time = (v: unknown) =>
      typeof v === "number" && Number.isFinite(v) && v >= 0
        ? offsetSeconds + v
        : null;
    return [
      {
        text: s.text,
        start: time("start" in s ? s.start : null),
        end: time("end" in s ? s.end : null),
        speaker:
          "speaker" in s && typeof s.speaker === "string" ? s.speaker : null,
      },
    ];
  });
}
// A transport failure can mean a paid request already completed. Retry only
// explicit rejections, never ambiguous outcomes.
export async function retryRateLimit<T>(
  send: () => Promise<T>,
  retry: (error: unknown) => boolean,
  limit: number,
  wait: (attempt: number) => Promise<void>,
) {
  for (let attempts = 0; ; attempts++) {
    try {
      return await send();
    } catch (e) {
      if (attempts >= limit || !retry(e)) throw e;
      await wait(attempts + 1);
    }
  }
}
