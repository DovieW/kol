# Optional provider bridge, version 1

Use only for a deliberately selected Desktop Mods source. It is not a
prerequisite for the client, a network listener or a credential export.

A compiled client starts the trusted installed `mods provider-bridge --stdio`
directly, without a shell. Send **one** UTF-8 JSON object over an anonymous
stdin pipe, close the write end, read one UTF-8 JSON response followed by LF
from stdout, and wait for exit. No payloads or credentials in arguments,
environment overrides, diagnostics, or log files. Limit each direction to
40 MiB including encoding. Use standard padded base64 for binary fields.
An empty, oversized, late, malformed or incomplete operation response is an
**unknown outcome**; never turn it into an automatic paid resubmission.

The helper determines the actual calling binary from its OS process and
matches the client family. Provider grants are local to a verified executable
name and SHA-256. A user selects every build to approve in AI Providers.
A source interpreter, arbitrary script or unrecognized executable does not
qualify. This prevents accidental delegation; it isn't a sandbox against
a malicious user controlling the account or installation.

## Discovery

```json
{"v":1,"client":"kol","op":"status"}
```

Clients: `kol` (native and Transcribe) or `imagegen`. Success is
`{"v":1,"ok":true,"data":{...}}`. Discovery data includes
`providers[provider] = {granted,configured,models:{task:[id,...]}}` and
optional `defaults[task] = {provider,model}`. Intersect with the client
catalog. Configured means a stored credential is present, **not** verified
billing, network connectivity or entitlement. A default is only a suggestion.
No inference or key retrieval is needed to check grants.

## Dispatch

Require exactly `v`, `client`, `op`, `provider`, `model`, and `data`. Use
version 1, a supported client/provider pair and an exact supported model ID.
A grant must still be active at dispatch. There are no URL, key, header,
redirect or arbitrary HTTP options. Supported operations:

- Kol → OpenAI or Groq: `transcribe` with
  `{format:"wav"|"mp3",audio,language,prompt}`. Audio up to 25 MiB decoded.
  Use `"auto"` to omit the hint, or a language code. Use an empty prompt for
  models without prompt support. Result: `{text,segments,usage}`. Segments
  contain text and optional speaker, start and end.
- For live OpenAI transcription only, `transcribe` takes an empty object for
  GPT Live Transcribe or GPT Realtime Whisper. The approved executable receives
  a temporary Realtime session secret (30-second creation window), never the
  provider key. It opens its own transcription socket. Treat the session
  secret as sensitive: do not persist, expose it to the UI, or log it.
- OpenAI `text` accepts optional `service_tier`, `effort` and boolean
  `stream`. For streaming only, before the final response the helper can emit
  lines prefixed by @ followed by a JSON object with a `delta` string.
  These are previews only. An incomplete response must not be sent.
- Kol → OpenAI or Groq: `text` with `{instructions,input}`. Instructions up to
  16 KiB, text input up to 2 MiB. Result: `{text,usage}`.
- ImageGen → OpenAI: `image` with
  `{prompt,settings,references,mask,markup}`. References are a list of up to
  16 encoded PNG/JPEG/WebP files; omit neither edit field, use null when
  unused. At most one PNG mask or markup, requiring a reference. Accepted
  settings are restricted to size, quality, background, output format,
  compression, moderation, complexity, frame count and duration; intersect
  with model capabilities. Result: `{image,format,usage}` for one output.

Errors are `{"v":1,"ok":false,"code":"..."}`. A missing helper, incompatible
version, `unrecognized_client`, `access_denied`, `unconfigured`,
`invalid_request`, `unsupported_selection`, `unsupported_option`,
`request_too_large` or `unavailable` needs local attention. A
`provider_<status>` error reports a rejection without its body. Only a
definite rate rejection may be retried according to a client's retry policy.
Treat `unconfirmed` and transport failures after dispatch as possibly billed.
Never switch credentials or providers implicitly. Revocation blocks future
requests, not work the remote provider already received.
