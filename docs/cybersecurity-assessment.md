# Kol cybersecurity assessment

**Review date** 29 December 2026

**Scope** Windows x64, macOS on Apple silicon, the optional Chrome extension and the organization service.

**Status** Source review and test evidence for the Kol 4.3.5 source tree. Production signing, endpoint approval and the deployed configuration require separate verification.

## Decisions for Security

| Item | Current position | Decision or evidence required |
|---|---|---|
| Gateway usage | The configured AI gateway can enforce model restrictions and spending limits. A shared, scoped virtual key reaches each enrolled user. | Accept or reject the customer attribution risk below. Verify the effective global cap and reset interval at the gateway. |
| Software distribution | The application owner publishes Kol from [DovieW/kol](https://github.com/DovieW/kol/releases) on public GitHub. An internal mirror is optional. | Approve the publisher, source, signing process and update channel. Retain the exact reviewed artifacts and their checksums. |
| Endpoint control | One application supports personal and managed installations. Machine policy selects the configuration service and update owner. | Approve signed software in endpoint policy by verified publisher and product. Keep user-writable folders outside the allow rule. |
| Data protection | Local audio and text retention have no default expiry. Managed diagnostics can identify an account. | Approve retention, backup, disk encryption, access to reporting and gateway data handling. |
| Feature policy | The same service supplies defaults and exceptions. Restrictions apply in the supported client. | Verify identity at the proxy and enforce sensitive API access at the gateway. Require a policy-aware client and service. |

## Technology and dependencies

| Component | Technology | Distribution |
|---|---|---|
| Resident process, window and CLI | C++20, [Qt 6.12.1](https://download.qt.io/archive/qt/6.12/6.12.1/), Qt Quick/QML, Qt Network, WebSockets, SQL, Multimedia, SVG and platform APIs | Desktop package. Uses the system wallet and a local SQLite database. |
| Retained audio | libopus 1.6 and libogg 1.3.6, linked into native code | Desktop package. Playback can use Qt's FFmpeg backend. |
| Windows | Win32, COM, MSVC runtime, Inno Setup, optional PowerShell bootstrap | Native x64 installer. No Git Bash dependency for standard installation or sign-in. |
| macOS | Objective-C++, Apple frameworks, Sparkle 2.11.1 | Apple silicon, macOS 14.4 or later. DMG and optional managed PKG. |
| Organization service | Go 1.26, HTTP, `modernc.org/sqlite`, embedded HTML and JavaScript | Single service container. Runs as non-root with a read-only root filesystem and a persistent database volume in the supplied Compose configuration. |
| Browser integration | Chrome Manifest V3, JavaScript and native messaging | Separate extension and host registration. Optional. |
| Build tools | CMake, Ninja, platform compilers and SDKs, Python for Qt, Node.js for packaging and tests | Build environment only. |
| Standalone transcription workbench | TypeScript, Bun and npm dependencies | Separate optional product. The desktop package contains no Bun executable or bundled TypeScript workbench. File and YouTube jobs require this additional component. |

### Reviewed package contents

- **Windows** includes the application executables `kol-desktop.exe`, `kol-window.exe` and `kol.exe`. The staged runtime includes Qt DLLs and plugins, the SQLite driver, Microsoft C++ runtime and DirectX libraries, and [FFmpeg 9.0.2](https://github.com/FFmpeg/FFmpeg/tree/n9.0.2) libraries `avcodec-63`, `avformat-63`, `avutil-61`, `swresample-7` and `swscale-10`. The SDK identifies these libraries as LGPL 2.1 or later.
- **Service dependencies** include `modernc.org/sqlite`, `modernc.org/libc`, `modernc.org/mathutil`, `modernc.org/memory`, `golang.org/x/sys`, `github.com/dustin/go-humanize`, `github.com/google/uuid` and `github.com/remyoudompheng/bigfft`. The service inventory records the selected versions and module checksums.
- **The optional workbench** uses Bun 1.4.5, OpenTUI and SolidJS. Its npm tree and external media tools require independent approval if installed.

The [native dependency register](../packaging/dependencies.json), [Go module manifest](../service/go.mod) and [workbench lockfile](../package-lock.json) record dependency versions. The package inventory identifies files in each staged desktop build.

## Supply chain and security checks

New versions of reviewed dependencies have a **seven-day minimum age**. The check uses seven complete 24-hour periods. Unknown or invalid dates fail the check. Changes to version pins, hashes, dates and workflow code require review.

| Control in this source tree | Coverage and limits |
|---|---|
| [Dependency checks](../tools/dependency-policy.mjs) | Reviewed native dependencies, selected build tools and full commit IDs for third-party Actions. Go module timestamps and npm registry publication dates include transitive dependencies. An isolated, hash-pinned pip uses a seven-day cutoff for Qt tool dependencies from PyPI. This depends on index upload dates. The compiler cache stays off during its waiting period. |
| Integrity | SHA-256 for fetched codecs and Sparkle. Digest-pinned Go builder, `go.sum` and `go mod verify`. Exact npm versions, registry URLs, SHA-512 integrity and disabled install scripts. |
| [Service and native checks](../.github/workflows/ci.yml) | `go vet`, race-enabled tests, `govulncheck` and Cppcheck on native C++ sources. Cppcheck excludes tests and the Apple Objective-C++ input backend. |
| [Platform checks](../.github/workflows/platform.yml) | Native unit and integration tests, packaging checks, optional workbench tests and `npm audit` at the high-severity threshold. |
| Release controls | The release workflow selects successful CI artifacts for the tagged commit and computes SHA-256 checksums. A checksum from the download site alone cannot establish publisher identity. Production packages require independent signature checks. |

The seven-day rule reduces exposure to newly published compromised releases. It cannot detect every malicious change. Native code, build scripts, developer credentials, browser permissions and distribution accounts remain supply-chain risks. Runner images, operating system updates, compiler and SDK internals, Qt's embedded third-party code and transitive dependencies of build-only tools are outside the complete age check. Go module time can predate public availability. Check [Qt support](https://doc.qt.io/qt-6/qt-releases.html), publicly available patches, upstream advisories and the inventory for each build. A Qt LTS designation does not guarantee access to all commercial patches. These checks do not constitute a penetration test or a complete binary vulnerability scan.

## Verification record

These results cover the 29 December 2026 development build through source revision `00250e2e861a`. Repeat the checks for the exact release before distribution.

| Check | Observed result |
|---|---|
| Native code and interface | Cppcheck passed for the scope above. All 20 Linux native tests and 142 Qt Quick tests passed. A virtual microphone test confirmed Opus retention and input release after a simulated lock. |
| Windows | The x64 application and unsigned Inno Setup package built successfully. The staged window test passed. All 11 selected native test executables passed, including organization policy and Windows update tests. |
| Service | Module verification, `go vet`, race-enabled tests and the isolated client enrollment and policy tests passed. `govulncheck` found no reachable advisories using a local copy of the public database dated 16 December 2026. The database timestamp matched the [upstream revision](https://github.com/golang/vulndb/commit/f764e30d5e27e614a783fcc8692f29c18c7a55e5) observed during review. The [public database index](https://vuln.go.dev/index/db.json) confirmed the date. The live scanner received invalid compressed data. Refresh before release. |
| Workbench | After dependency updates, `npm audit` reported zero known vulnerabilities in the lockfile. This check covers the optional npm tree. |
| Inventories | The Windows inventory covers 1,473 staged files and four libraries. The service inventory lists eight modules. Both passed validation against the [CycloneDX 1.6 schema](https://github.com/CycloneDX/specification/tree/1.6/schema). |
| Pending | Production signing, trusted installation, managed upgrade and OS lock tests on target devices, endpoint approval and the macOS build and notarization remain unverified. The [Sparkle 2.11.1](https://github.com/sparkle-project/Sparkle/releases/tag/2.11.1) waiting period ends at 03:53:02 UTC on 30 December 2026. |

## Credentials and AI requests

1. The desktop contacts the organization's HTTPS configuration endpoint. A trusted proxy authenticates the request and adds a server-side authorization token. The configuration service can return a scoped gateway key to an authorized client requesting managed credentials. The proxy token and the optional billing administrator key remain on the server.
2. The desktop saves the work key in Windows Credential Manager or macOS Keychain. The application must be able to use this key. A user or process with equivalent access may recover it.
3. The desktop sends dictation audio to the selected speech endpoint. If cleanup is enabled, the configured text endpoint receives the transcript and applicable instructions. Screenshot context requires separate user activation. The organization service does not relay these model requests.
4. The gateway controls allowed models and budgets for the managed key. The configuration service's model lists are suggestions. A personal provider can have different controls. An organization that requires exclusive use of the gateway must also enforce network or provider restrictions.

**Open risk — shared budget and attribution.** The desktop supplies `x-litellm-customer-id`. Without independent identity validation at the gateway, changing that identifier can misattribute charges and defeat individual limits. Exhausting a shared budget can interrupt service for all users. Verify the key scope, aggregate cap, reset period and enforcement before deployment. Keep the key revocable, monitor aggregate spend and confirm the gateway rejects requests beyond the cap.

## Microphone and local data

- Idle microphone warming and pre-roll are off by default. Dictation, microphone tests, first-run microphone selection and enabled meetings can open inputs. The finder compares enabled microphones locally. Warming can keep an input open for up to 30 minutes. Optional pre-roll retains up to **500 ms** in memory for the next recording.
- A supported session lock releases the microphone, stops tests, pauses an active meeting and cancels dictation. Normal retention rules apply. Verify lock, disconnect and resume on the target operating system and remote desktop configuration.
- Windows stores per-user data under `%LOCALAPPDATA%\Kol`. macOS uses `~/Library/Application Support/Kol`. `KOL_HOME` can override the root. Program Files contains the program. Settings, `dictations.sqlite3` and the `audio` directory stay under the user's data root. Local AppData normally stays out of roaming profiles. Profile containers, backup agents and redirection can still copy it.
- The default retains audio, text and canceled recordings. A canceled recording can be transcribed later. Archiving changes visibility only. Deletion and retention settings are separate. Local database and audio files rely on OS permissions and disk encryption. Use BitLocker or FileVault and review backups.
- New retained dictations and meeting takes are compressed locally as Ogg Opus, mono at 24 kbit/s. A 60-second test produced 184,802 bytes, approximately **11.1 MB/hour**. Capture uses temporary 16 kHz, 16-bit mono PCM at **115.2 MB/hour**. The original is kept if compression fails. Existing WAV files retain their format. Allow extra space for temporary files, imported media and the database.
- System-wide shortcuts, clipboard access and simulated input support dictation delivery. Accessibility, microphone, screen capture and browser permissions should match the enabled features.
- Automatic paste leaves the latest delivered dictation on the system clipboard by default, including when local transcript retention is disabled. Other applications with clipboard access can read it. Clipboard managers, OS history and cross-device sync can retain copies independently of Kol. Users can request clipboard restoration in **Settings → Shortcuts**. Restoration depends on the platform and paste outcome. It cannot remove copies already collected by other software. Use history-only delivery to avoid automatic clipboard writes and review any rules that override delivery.

## Reporting and administrative access

Health and aggregate usage share one setting. Diagnostic reporting has its own switch. New managed HTTPS setups enable sharing by default. A user can disable sharing and diagnostics separately. Reports may include an installation identifier, account, organization, version, platform, aggregate usage, status and coded errors including delivery stages and shortcut actions. The reporting schema excludes transcripts, audio, screenshots, clipboard contents and credentials. This exclusion applies to reporting. Speech and cleanup requests have the data flows described above.

The [service](../service/README.md) restricts dashboard exposure to a separate administration listener. The supplied Compose file binds that port to loopback. Verify the deployed tunnel, host permissions and proxy rules. Do not publish the administration listener. Error ingestion prunes entries older than 30 days and limits stored errors to 10,000. Usage ingestion prunes daily records older than 366 days. Installation records and legacy totals persist until administrative removal. Review database copies, access logs and backups separately.

## Deployment and policy

- Use the [managed deployment guide](managed-deployment.md) for installation scope, machine updates, publisher verification, account grants and extension registration. The IT deployment agent controls the maintenance schedule. Confirm the actual cadence with Desktop Support.
- The managed defaults hide and disable Meetings, YouTube, file jobs, Desktop Mods and general CLI access. The native CLI remains installed for setup, version information and required integration protocols. The service can set each feature globally and override it for accounts authenticated by the proxy.
- Screenshot context and AI cleanup start off and can be enabled by the user unless restricted. The optional browser extension requires separate installation. It uses `tabs` to match the active HTTP or HTTPS address locally, `storage` for rules and `nativeMessaging` to communicate with Kol. Incognito access is disabled. Local settings and cached policy are user-accessible. Cached grants may remain effective offline. Enforce access to protected services at the server.
- The application owner maintains the signing credentials. Store exportable signing material and recovery information in a secure vault. Use MFA, restrict access, keep recovery and revocation procedures current and comply with the certificate issuer's private-key storage requirements. Hardware-bound keys remain in their authorized provider. Never distribute signing keys with the application.
- Windows production signing uses Authenticode and a timestamp. macOS production distribution uses Developer ID, hardened runtime and notarization. Sparkle uses a separate update signature. Unsigned development builds and ad hoc Mac signatures do not meet the production acceptance criteria.

## Licensing and acceptance

Kol is [MIT licensed](../LICENSE). Opus and Ogg use BSD-style licenses. Sparkle uses MIT. The packaged notices include the applicable icon licenses, Qt license texts and codec notices. Review the exact Qt modules, FFmpeg build, redistributable runtime, optional tools, trademark use and corresponding source obligations before public distribution. Keep replacement and debugging rights required by the applicable Qt license. See [Qt licensing obligations](https://www.qt.io/development/open-source-lgpl-obligations), [Opus](https://opus-codec.org/release/stable/2025/12/15/libopus-1_6.html) and [Sparkle](https://sparkle-project.org/documentation/).

Record the release hashes, signer identities, dependency inventory, scan date, outstanding advisories and Security's decision on shared billing. On representative managed Windows and Mac devices, verify install, first sign-in, disabled features, per-user exceptions, lock behavior, update deferral, recovery and uninstall. Report vulnerabilities using the [private disclosure process](../SECURITY.md).
