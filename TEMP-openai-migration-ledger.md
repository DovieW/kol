# OpenAI API Migration Decision Ledger

Kol (native Qt, terminal, extension and optional Desktop Mods). User approved all stages together: retire old OpenAI choices, add live preview and single paste, then model-specific tiers, reasoning and offline metadata. Existing credentials only; no changes to account retention or regional settings.

## Workflow evidence

| Workflow | Decision and checks |
|---|---|
| Dictation | GPT Transcribe or existing Groq uploads. GPT Live Transcribe and GPT Realtime Whisper via WebSocket. Native CTest loopback and X11 smoke. |
| Native cleanup | GPT-6 Luna default, Terra, Sol and both Astras via Responses SSE. Groq retained. Mock SSE and overlay tests. |
| Files, compare and CLI | Upload-only models; Microsoft for speakers. Responses for OpenAI text. npm test and packaged window smoke. |
| Desktop Mods | Approved local bridge, ephemeral Realtime session and streamed deltas. pytest provider tests. |
| App and site overrides | Shared rewrite catalog, Chromium smoke standalone and with Browser Mods. Local import and rejection tested in library_test. |

References: [Deprecations](https://developers.openai.com/api/docs/deprecations/), [Ultrafast](https://developers.openai.com/api/docs/guides/ultrafast-mode). Only 6.2 Sol and Astra offer Ultrafast in the bundle. 6.3 Astra excludes it.

## Model Selection

| Guidance item | Applicable | Supported | Decision | Implemented | Rationale or evidence |
|---|---|---|---|---|---|
| Record a concrete supported model recommendation and suitability for each workload; models may be shared. | yes | yes | implemented | [x] | Approved GPT Transcribe and Luna defaults; faster tiers opt-in to control cost. |
| Preserve an appropriate existing model; confirm material model or capability-tier changes. | yes | yes | implemented | [x] | Approved GPT Transcribe and Luna defaults; faster tiers opt-in to control cost. |
| Account for workload quality, speed, latency, and cost. | yes | yes | implemented | [x] | Approved GPT Transcribe and Luna defaults; faster tiers opt-in to control cost. |

## Instruction File Naming

| Guidance item | Applicable | Supported | Decision | Implemented | Rationale or evidence |
|---|---|---|---|---|---|
| Preserve existing instruction files; add compatibility files only with explicit approval, without renaming or rewriting existing files. | no | unknown | not applicable | [ ] | No instruction file changes needed. |

## Migrate from Chat Completions to the Responses API

| Guidance item | Applicable | Supported | Decision | Implemented | Rationale or evidence |
|---|---|---|---|---|---|
| Migrate applicable OpenAI workloads to the Responses API. | yes | yes | implemented | [x] | Responses for OpenAI text; speech uses audio endpoints. |
| Preserve existing product behavior and approved provider compatibility. | yes | yes | implemented | [x] | Responses for OpenAI text; speech uses audio endpoints. |

## Streaming

| Guidance item | Applicable | Supported | Decision | Implemented | Rationale or evidence |
|---|---|---|---|---|---|
| Preserve existing streaming and user-visible output behavior. | yes | yes | implemented | [x] | Native SSE preview, final-only file output. See provider_test. |
| Add streaming only where responsiveness benefits justify the approved change. | yes | yes | implemented | [x] | Native SSE preview, final-only file output. See provider_test. |
| Adapt typed Responses streaming events to existing rendering and consumption paths. | yes | yes | implemented | [x] | Native SSE preview, final-only file output. See provider_test. |
| Preserve complete-response workflows and defer disproportionate implementation changes. | yes | yes | implemented | [x] | Native SSE preview, final-only file output. See provider_test. |

## WebSocket Mode

| Guidance item | Applicable | Supported | Decision | Implemented | Rationale or evidence |
|---|---|---|---|---|---|
| Assess persistent transport for long-running or tool-heavy workflows. | no | unknown | not applicable | [ ] | No persistent Responses transport for independent rewrites; Realtime socket only for audio. |
| Preserve existing HTTP and streaming behavior when WebSockets add insufficient value. | no | unknown | not applicable | [ ] | No persistent Responses transport for independent rewrites; Realtime socket only for audio. |
| Handle structured errors, failed or incomplete responses, and provider-specific concurrency limits; OpenAI allows one active response per `stream_id` lane, with concurrent lanes. | yes | yes | implemented | [x] | Live errors fail closed without reconnecting or replaying drafts. |
| Recover failed turns according to storage and Zero Data Retention requirements. | yes | yes | implemented | [x] | Live errors fail closed without reconnecting or replaying drafts. |
| Reconnect safely without duplicating visible output or side-effecting tool calls. | yes | yes | implemented | [x] | Live errors fail closed without reconnecting or replaying drafts. |

## Data Privacy and Residency

### Zero Data Retention

| Guidance item | Applicable | Supported | Decision | Implemented | Rationale or evidence |
|---|---|---|---|---|---|
| Explicitly confirm Zero Data Retention and other retention requirements. | no | unknown | not applicable | [ ] | No ZDR policy asserted or verified; no account policy changes. |
| Verify endpoint, model, feature, tool, caching, and background-execution compatibility. | no | unknown | not applicable | [ ] | No ZDR policy asserted or verified; no account policy changes. |
| Configure stateless storage behavior when required. | yes | yes | implemented | [x] | Responses store:false, no new content logging. Not a ZDR guarantee. |
| Preserve existing privacy and storage expectations. | yes | yes | implemented | [x] | Responses store:false, no new content logging. Not a ZDR guarantee. |

### Data Residency

| Guidance item | Applicable | Supported | Decision | Implemented | Rationale or evidence |
|---|---|---|---|---|---|
| Identify required storage and processing jurisdictions. | no | unknown | not applicable | [ ] | No regional changes requested. Existing provider endpoints retained. |
| Verify project settings, regional endpoints, and regional model or feature availability. | no | unknown | not applicable | [ ] | No regional changes requested. Existing provider endpoints retained. |
| Confirm residency or regional-processing tradeoffs with the developer. | no | unknown | not applicable | [ ] | No regional changes requested. Existing provider endpoints retained. |

## Processing Tiers

| Guidance item | Applicable | Supported | Decision | Implemented | Rationale or evidence |
|---|---|---|---|---|---|
| Assess tier requirements separately for each distinct workload. | yes | yes | implemented | [x] | Standard default; Fast opt-in instead of Priority. Flex only on Luna. See src/writing.json. |
| Standard processing. | yes | yes | implemented | [x] | Standard default; Fast opt-in instead of Priority. Flex only on Luna. See src/writing.json. |
| Priority processing. | yes | yes | implemented | [x] | Standard default; Fast opt-in instead of Priority. Flex only on Luna. See src/writing.json. |
| Flex processing. | yes | yes | implemented | [x] | Standard default; Fast opt-in instead of Priority. Flex only on Luna. See src/writing.json. |
| Batch processing. | no | unknown | not applicable | [ ] | Synchronous tasks; no batch or reserved capacity. |
| Reserved processing. | no | unknown | not applicable | [ ] | Synchronous tasks; no batch or reserved capacity. |
| Confirm pricing, latency, availability, retention, and developer preferences. | yes | yes | implemented | [x] | Cost warning for optional tiers; no automatic upgrades or entitlement assumptions. |

## Prompt Caching

### Prompt Cache Keys

| Guidance item | Applicable | Supported | Decision | Implemented | Rationale or evidence |
|---|---|---|---|---|---|
| For GPT-5.6 and later, omit new cache keys by default and preserve existing keys; for earlier models, use stable cache keys for reusable prompt prefixes. | yes | yes | implemented | [x] | Separate instructions and input, no new cache keys. |
| Avoid cache-key and prefix fragmentation. | yes | yes | implemented | [x] | Separate instructions and input, no new cache keys. |

### Extended Cache Retention for Earlier Models

| Guidance item | Applicable | Supported | Decision | Implemented | Rationale or evidence |
|---|---|---|---|---|---|
| Assess extended retention for eligible models against developer retention requirements. | no | unknown | not applicable | [ ] | Short, independent inputs; no cache retention changes or probes. |

### Explicit Cache Breakpoints for GPT-5.6 and Later

| Guidance item | Applicable | Supported | Decision | Implemented | Rationale or evidence |
|---|---|---|---|---|---|
| Apply supported explicit breakpoints to stable, reusable content. | no | unknown | not applicable | [ ] | Short, independent inputs; no cache retention changes or probes. |
| Choose implicit or explicit-only caching according to conversation and privacy requirements; record any breakpoint deferral separately. | no | unknown | not applicable | [ ] | Short, independent inputs; no cache retention changes or probes. |

### Prompt Cache Diagnostics

| Guidance item | Applicable | Supported | Decision | Implemented | Rationale or evidence |
|---|---|---|---|---|---|
| Plan how to obtain a suitable comparison response ID and use `prompt_cache_options.comparison_response_id` on eligible GPT-5.6-and-later Responses requests; record evidenced workflow or retained-framework limitations. | no | unknown | not applicable | [ ] | Short, independent inputs; no cache retention changes or probes. |

## State Management

| Guidance item | Applicable | Supported | Decision | Implemented | Rationale or evidence |
|---|---|---|---|---|---|
| Select local or server-side state according to architecture, privacy, and developer approval. | yes | yes | implemented | [x] | One local request per rewrite. |
| Preserve complete conversation, reasoning, tool-call, and tool-output replay for stateless workflows. | no | unknown | not applicable | [ ] | No conversation history. |
| Use stored-response chaining only when retention is permitted and approved. | no | unknown | not applicable | [ ] | No conversation history. |

### Instruction Persistence Gotcha

| Guidance item | Applicable | Supported | Decision | Implemented | Rationale or evidence |
|---|---|---|---|---|---|
| Preserve durable instructions across stateless replay and stored-response chaining. | yes | yes | implemented | [x] | Resend instructions per call. |
| Replay instruction input items or resend top-level instructions when required. | yes | yes | implemented | [x] | Resend instructions per call. |

## Reasoning

### Encrypted Reasoning Items

| Guidance item | Applicable | Supported | Decision | Implemented | Rationale or evidence |
|---|---|---|---|---|---|
| Preserve complete encrypted reasoning items across stateless turns and tool calls. | no | unknown | not applicable | [ ] | No reasoning replay. |
| Preserve original ordering, encrypted payloads, and tool-call identifiers. | no | unknown | not applicable | [ ] | No reasoning replay. |
| Avoid replacing original reasoning items with summaries or reconstructed text. | no | unknown | not applicable | [ ] | No reasoning replay. |

### Reasoning Effort

| Guidance item | Applicable | Supported | Decision | Implemented | Rationale or evidence |
|---|---|---|---|---|---|
| Explicitly configure supported reasoning effort for each applicable model and workload. | yes | yes | implemented | [x] | Auto uses lowest supported effort. Validated overrides in settings and writingOptions. |
| Preserve established preferences or confirm new quality, latency, and cost tradeoffs. | yes | yes | implemented | [x] | Auto uses lowest supported effort. Validated overrides in settings and writingOptions. |
| Verify selected model and provider support. | yes | yes | implemented | [x] | Auto uses lowest supported effort. Validated overrides in settings and writingOptions. |

### Reasoning Preservation

| Guidance item | Applicable | Supported | Decision | Implemented | Rationale or evidence |
|---|---|---|---|---|---|
| Assess supported cross-turn versus current-turn reasoning preservation. | no | unknown | not applicable | [ ] | No conversation or tool preambles. |
| Preserve required history while respecting context size, latency, privacy, and developer preferences. | no | unknown | not applicable | [ ] | No conversation or tool preambles. |

### Reasoning Summaries and Tool-Call Preambles

| Guidance item | Applicable | Supported | Decision | Implemented | Rationale or evidence |
|---|---|---|---|---|---|
| Assess reasoning summaries and tool-call preambles for the existing product experience. | no | unknown | not applicable | [ ] | No conversation or tool preambles. |
| Preserve existing user-visible behavior and distinguish summaries from verbosity and message phases. | no | unknown | not applicable | [ ] | No conversation or tool preambles. |
| Verify selected model, provider, and SDK support. | no | unknown | not applicable | [ ] | No conversation or tool preambles. |

## Verbosity

| Guidance item | Applicable | Supported | Decision | Implemented | Rationale or evidence |
|---|---|---|---|---|---|
| Configure supported response verbosity for each applicable request. | yes | yes | implemented | [x] | Approved low verbosity for clean text. |
| Preserve established preferences or ask the developer before selecting a new setting. | yes | yes | implemented | [x] | Approved low verbosity for clean text. |
| Confirm output-length, user-experience, latency, cost, model, and provider compatibility. | yes | yes | implemented | [x] | Approved low verbosity for clean text. |

## Maximum Output Tokens

| Guidance item | Applicable | Supported | Decision | Implemented | Rationale or evidence |
|---|---|---|---|---|---|
| Preserve existing output limits when appropriate. | yes | yes | implemented | [x] | No new arbitrary cap; incomplete streams fail. |
| Avoid inventing a limit without an application or developer requirement. | yes | yes | implemented | [x] | No new arbitrary cap; incomplete streams fail. |
| Account for both visible output and reasoning tokens. | yes | yes | implemented | [x] | No new arbitrary cap; incomplete streams fail. |

## Assistant Message Phases

| Guidance item | Applicable | Supported | Decision | Implemented | Rationale or evidence |
|---|---|---|---|---|---|
| Preserve supported assistant-message phases across requests and replay. | no | unknown | not applicable | [ ] | No assistant history or context to compact. |
| Retain structured assistant outputs rather than collapsing them to plain text. | no | unknown | not applicable | [ ] | No assistant history or context to compact. |
| Test relevant commentary and tool-loop behavior. | no | unknown | not applicable | [ ] | No assistant history or context to compact. |

## Context Compaction

| Guidance item | Applicable | Supported | Decision | Implemented | Rationale or evidence |
|---|---|---|---|---|---|
| Assess native compaction for long-running conversations and tool-heavy workflows. | no | unknown | not applicable | [ ] | No assistant history or context to compact. |
| Confirm changes to compaction strategy with the developer. | no | unknown | not applicable | [ ] | No assistant history or context to compact. |
| Configure appropriate in-request or standalone compaction and thresholds. | no | unknown | not applicable | [ ] | No assistant history or context to compact. |
| Preserve encrypted compaction items during manual state management. | no | unknown | not applicable | [ ] | No assistant history or context to compact. |
| Verify privacy requirements and model or provider compatibility. | no | unknown | not applicable | [ ] | No assistant history or context to compact. |

## Structured Outputs

| Guidance item | Applicable | Supported | Decision | Implemented | Rationale or evidence |
|---|---|---|---|---|---|
| Preserve required structured-output schemas, validation, parsing, and error handling. | no | unknown | not applicable | [ ] | Plain text output only. |
| Verify model and provider compatibility and add focused schema tests. | no | unknown | not applicable | [ ] | Plain text output only. |
| Avoid imposing structured outputs on unrestricted-text workflows. | no | unknown | not applicable | [ ] | Plain text output only. |

## Tools

### Tool Choice

| Guidance item | Applicable | Supported | Decision | Implemented | Rationale or evidence |
|---|---|---|---|---|---|
| Preserve automatic, required, or restricted tool-selection behavior. | no | unknown | not applicable | [ ] | No model-callable tools in this application. |
| Confirm meaningful changes to tool-use policy with the developer. | no | unknown | not applicable | [ ] | No model-callable tools in this application. |

### Tool Search and Additional Tools

| Guidance item | Applicable | Supported | Decision | Implemented | Rationale or evidence |
|---|---|---|---|---|---|
| Assess deferred tool discovery for large or dynamic tool catalogs. | no | unknown | not applicable | [ ] | No model-callable tools in this application. |
| Preserve correctly positioned additional-tool items and append-only replay. | no | unknown | not applicable | [ ] | No model-callable tools in this application. |
| Maintain stable cached prefixes without unnecessary tool-search complexity. | no | unknown | not applicable | [ ] | No model-callable tools in this application. |
| Confirm adoption or higher-lift implementation with the developer. | no | unknown | not applicable | [ ] | No model-callable tools in this application. |

### Parallel Tool Calls

| Guidance item | Applicable | Supported | Decision | Implemented | Rationale or evidence |
|---|---|---|---|---|---|
| Assess concurrent execution of independent tools. | no | unknown | not applicable | [ ] | No model-callable tools in this application. |
| Preserve execution order, shared-state assumptions, approvals, and side-effect controls. | no | unknown | not applicable | [ ] | No model-callable tools in this application. |
| Confirm behavior-changing concurrency with the developer. | no | unknown | not applicable | [ ] | No model-callable tools in this application. |

### Programmatic Tool Calling

| Guidance item | Applicable | Supported | Decision | Implemented | Rationale or evidence |
|---|---|---|---|---|---|
| Assess supported programmatic coordination of tool calls. | no | unknown | not applicable | [ ] | No model-callable tools in this application. |
| Verify model, provider, SDK, tool, and execution-environment support. | no | unknown | not applicable | [ ] | No model-callable tools in this application. |
| Preserve permissions, approvals, side-effect controls, and application behavior. | no | unknown | not applicable | [ ] | No model-callable tools in this application. |
| Distinguish programmatic calling from ordinary sequential or parallel function calling. | no | unknown | not applicable | [ ] | No model-callable tools in this application. |
| Test execution, results, failures, and changed approval behavior. | no | unknown | not applicable | [ ] | No model-callable tools in this application. |

### Model-Aligned Tool Interfaces

| Guidance item | Applicable | Supported | Decision | Implemented | Rationale or evidence |
|---|---|---|---|---|---|
| Assess conventional repository-search, patch-oriented editing, or other model-aligned tool interfaces. | no | unknown | not applicable | [ ] | No model-callable tools in this application. |
| Confirm higher-lift tool redesign with the developer before implementation. | no | unknown | not applicable | [ ] | No model-callable tools in this application. |

## Outcome

Implementation complete locally across approved stages. Linux tests and synthetic checks above passed; no paid calls, physical microphone acceptance, platform entitlement checks, Windows or macOS validation. No deployment. Public metadata supplements reasoning levels, not tier guarantees. New protocols and broker allowlists require code changes.
