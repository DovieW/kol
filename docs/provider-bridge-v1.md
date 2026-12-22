# Optional provider bridge, versions 1 and 2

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
matches the client family. Recent Desktop Mods releases recognize a user-approved
installation as well as older build-specific grants. Moving the executable or
using a build-specific grant can require another approval in AI Providers.
A source interpreter, arbitrary script or unrecognized executable does not
qualify. This prevents accidental delegation; it isn't a sandbox against
a malicious user controlling the account or installation.

## Discovery

```json
{"v":2,"client":"kol","op":"status"}
```

Clients: `kol` (native and Transcribe) or `imagegen`. Success is
`{"v":2,"ok":true,"data":{...}}`. Discovery data includes
`providers[provider] = {granted,configured,models:{task:[id,...]}}` and
optional `defaults[task] = {provider,model}`. Use only configured, granted accounts and their listed task/model pairs.
Configured includes keyless accounts and does **not** verify
billing, network connectivity or entitlement. A default is only a suggestion.
No inference or key retrieval is needed to check grants.

In v2, a granted row includes a plain-text display name, kind
(`openai`, `groq`, `custom`) and protocol (`chat`, `responses`). Persist its opaque
ID (`openai`, `groq`, or `custom-` plus 32 lowercase hex digits), not the name,
protocol or endpoint. Native snapshots tag additional IDs with their kind;
the wire uses only the ID. File jobs omit live models. Unknown models get no
OpenAI-specific options. Custom text requests normally contain only instructions and input.

Optional v2 image input for Kol cleanup: the broker must explicitly return
`providers[id].imageInputModels` as an array of model IDs. Kol intersects
this with the account's granted `models.text`, checks before capturing, and
rechecks at dispatch. Missing lists, v1 and unrecognized models are text-only.
On an unsupported selection Kol pauses for a decision, never downgrades to a
different provider or credential. The original Desktop Mods 0.3.6 build lacks
this field. Check the capability list at runtime instead of testing a version
number. Custom models must explicitly support both text and vision. The
[OpenAI image input formats](https://developers.openai.com/api/docs/guides/images-vision)
and [Groq vision guide](https://console.groq.com/docs/vision) describe the
provider request formats.

Only discovery may retry v1. Legacy imported endpoint hashes use v1 where the
broker only maps unique aliases. Missing or ambiguous grants require reselection.
Check status before dispatch; never replay a submitted operation on another version.
Linux uses the installed mods launcher, with the companion only for recognized
0.2.0–0.2.3 installs. An explicit absolute DESKTOP_MODS_BIN takes precedence.

## Dispatch

Require exactly `v`, `client`, `op`, `provider`, `model`, and `data`. Use
the discovered version, a supported client/provider pair and an exact supported model ID.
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
  16 KiB, text input up to 2 MiB. With the above v2 capability, `data.image`
  may contain one standard-base64 PNG or JPEG, up to 4 MiB decoded. No paths,
  URLs or data URI prefixes. This is a text operation, not an ImageGen request.
  Result: `{text,usage}`.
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
`provider_<status>` error reports a rejection without its body. Among these
rejections, only a rate limit qualifies for automatic retry. Treat
`unconfirmed` and transport failures after dispatch as possibly billed.
Kol's **Retry unanswered dictations** option permits one additional attempt
for a recorded dictation of 60 seconds or less with the same model and account.
Live transcription and cleanup use separate recovery controls.
Never switch credentials or providers implicitly. Revocation blocks future
requests, not work the remote provider already received.
