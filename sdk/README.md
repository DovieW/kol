# Kol Speech

Run npm run build with the TypeScript compiler from Kol, then npm test.
The ESM package accepts signed 16-bit mono PCM at 24 kHz. Pass a bounded
batch window, a cancellable transcribe callback, and transcript and error
handlers to createBatch. Push audio with write, request a boundary with
flush, and finish or abort once. The callback owns authenticated requests.
No credentials, native executables, network listeners or storage are included.
Use resolveRoute to compare a saved selection with available engines, accounts
and libraries before capturing audio. A missing selection requires user input.
