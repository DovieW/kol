# Managed deployment

Use the same Kol codebase for managed and personal installations. Target supported Windows x64 systems and Apple silicon Macs running macOS 14.4 or later. Check [Qt platform requirements](https://doc.qt.io/qt-6/supported-platforms.html) and apply the organization’s OS support policy. Review the [cybersecurity assessment](cybersecurity-assessment.md) and the [organization service](../service/README.md) before rollout.

## Release source and trust

1. Select the approved stable release from [DovieW/kol](https://github.com/DovieW/kol/releases/latest) or a byte-for-byte mirror. Keep the release tag, `SHA256SUMS`, package inventory and signer details with the deployment record.
2. Check the package hash and independently validate its signer against the identity approved by Security. Obtain the initial certificate thumbprint or Apple Team ID through a separate trusted channel. Development artifacts from CI can be unsigned or ad hoc signed. Reject those for managed rollout.
3. Request a publisher rule scoped to the approved certificate, product and Kol executables. Include the installer, uninstaller, `kol-desktop.exe`, `kol-window.exe`, `kol.exe` and any required scripts. Review DLL controls and vendor redistributables separately. Keep user-writable paths out of the allow rule. Test a subsequent signed upgrade against the same rule.
4. Agree on revocation and rotation before the signing certificate expires. During a signer change, distribute a package verified by IT and update the policy pin using the deployment agent. The automatic updater expects the same signer on the installed and incoming builds.

## Windows

The recommended path is a reviewed, signed Inno Setup executable delivered by the organization's software deployment system. No PowerShell bootstrap, public script execution or Git Bash is required. Run this command with administrator privileges using the approved package renamed to `KolSetup.exe`.

```cmd
KolSetup.exe /ALLUSERS /SP- /VERYSILENT /SUPPRESSMSGBOXES /NOCLOSEAPPLICATIONS /NORESTART /NORESTARTAPPLICATIONS /CONFIGURL=https://config.example.org
```

- `/ALLUSERS` installs in `%ProgramFiles%\Kol`. The Start menu entry uses the native executable. `/CONFIGURL` is optional and accepts an HTTPS service base without credentials, query or fragment. Each interactive user enrolls on launch. The installer stores no AI key. Set a user-context sign-in launch with the deployment system if required.
- `/CURRENTUSER` installs in `%LOCALAPPDATA%\Programs\Kol` by default. A user may choose a different directory. Execution remains subject to endpoint policy. The graphical installer offers scope selection on first installation and remembers the last scope.
- Upgrades preserve user data. Plan the transition from an existing per-user copy separately. Remove the old binaries and update old shortcuts and sign-in entries in that user's context. Verify the running path before retiring the prior channel. Avoid two active installations.
- The optional [PowerShell bootstrap](windows-setup.md) accepts `-InstallScope Machine`, `-InstallScope User` or `-InstallScope Auto`. Auto selects machine scope on a clean device and preserves an existing per-user installation. Only the machine installer elevates. The signed release bootstrap includes the expected certificate identifier. Set `-PublisherThumbprint` or the registry policy from an independent source for managed use. A machine install rejects a missing pin or timestamp. The bootstrap's `-ConfigUrl` applies to the invoking account. Use machine policy or Inno's `/CONFIGURL` for all users.
- `-Cli On` and `-Cli Off` control local CLI access where policy permits. A service restriction takes precedence. An automatic update never uses manual force mode.

Set the following values in the 64-bit registry at `HKLM\SOFTWARE\Policies\Kol` through the deployment system.

| Name | Type | Purpose |
|---|---|---|
| `ConfigUrl` | REG_SZ | HTTPS organization endpoint. Takes precedence over `HKLM\SOFTWARE\Kol\ConfigUrl` set by the installer. |
| `PublisherThumbprint` | REG_SZ | Approved 40-hex-digit certificate identifier for Windows publisher verification. File and timestamp signatures use SHA-256. |
| `ExternalUpdates` | REG_DWORD | Set to `1` to delegate updates to IT. Program Files installations already use this mode. |

### Machine updates

Use the IT agent to push each approved full installer, or have it invoke the installed, signed update helper at maintenance time. The helper requires 64-bit Windows PowerShell, administrative rights, a matching publisher pin and a machine install. Run it from its protected installation path.

```cmd
powershell.exe -NoProfile -NonInteractive -File "%ProgramFiles%\Kol\managed-update.ps1"
```

The helper reads `/v1/updates` from the configured service, respects pauses and stable rollout cohorts and checks GitHub's latest stable manifest. A machine below `KOL_UPDATE_MINIMUM` receives priority outside its rollout group. A pause or a preview channel still defers the update. The helper rejects invalid policy responses, invalid signatures, version mismatches and checksum mismatches. It skips an installed or older version. Exit code `1618` means Kol was running or the installed version changed. Retry at a later idle opportunity. Exit `0` indicates success or no eligible update. Investigate other errors. No scheduled task is installed. Confirm the organization's reboot schedule and retry rules with Desktop Support.

The built-in updater handles per-user Windows installations. See [release management](release-management.md) for idle checks and recovery.

## macOS

Use a Developer ID signed and notarized release. Validate the Team ID against the approved identity. Install the signed PKG through MDM or copy the validated app from the DMG into `/Applications`. Microphone access is required for recording. Accessibility is needed for automated insertion. Screen recording permission applies to enabled capture features.

Deliver managed preferences for `app.kol.dictation` in `/Library/Managed Preferences/app.kol.dictation.plist`. Use a string `ConfigUrl` for the HTTPS service and a Boolean `ExternalUpdates`. Set it to true when MDM owns deployment. Otherwise the app can use the signed Sparkle feed. Test microphone, paste and authorization prompts again after update.

## Features and Chrome

Configure `KOL_FEATURE_POLICY` on the [same service](../service/README.md#feature-policy). Upgrade the service before clients. Validate both a default account and an account with an approved exception. Clients must send `X-Kol-Features: 1` and the trusted proxy must overwrite client identity. A machine awaiting enrollment or missing legacy feature settings keeps restricted features disabled. The desktop keeps its last policy during a connection failure. Use an external gateway control if revocation must take effect immediately.

The optional PowerShell setup supports `-Diagnostics Off` to stop error reports and `-Sharing Off` to stop health and usage sharing. Use `-NoIdentity` only with a compatible gateway. It omits report attribution and the LiteLLM customer header. These choices leave previously received reports in the service. Verify the effective settings in the desktop before rollout.

Chrome integration is optional. Review the extension's `tabs`, `storage` and `nativeMessaging` permissions and use the approved extension distribution mechanism. The site-rules extension ID is `bglocbmjdnabacenioijcnlpdfgdnfpk`. Keep the native host restricted to that origin.

- Windows machine installation can add `/TASKS=browserhost` to register `app.kol.rules` under HKLM. Leave it out to keep registration optional. The extension itself is separate.
- On Mac, install [the host manifest](../packaging/macos/app.kol.rules.json) at `/Library/Google/Chrome/NativeMessagingHosts/app.kol.rules.json` with administrator ownership. It targets the application in `/Applications`.
- Set `featureBrowser` or `featureRules` to false to disable the corresponding integration. Remove registrations through the deployment system when retiring it.

File and YouTube jobs additionally require an independently reviewed workbench executable. The supported paths are `workbench\transcribe.exe` within the Windows application directory and `/Library/Application Support/Kol/Workbench/transcribe` on macOS. Kol does not look up this component on PATH. Leave it absent for the standard managed deployment.

## Production packaging

Build from the reviewed commit using the [development instructions](development.md). Set `KOL_PRODUCTION=1` in the signing environment only. Keep signing credentials off pull request runners.

| Target | Inputs and output |
|---|---|
| Windows | Set `KOL_WINDOWS_CERT_SHA1` to the certificate identifier in the current user's personal certificate store and `KOL_WINDOWS_TIMESTAMP_URL` to an approved HTTPS timestamp service. Run `tools/package-windows.ps1` with the Windows SDK signing tool and Inno Setup. Keep the signed `install.ps1` from the output directory with the signed EXE. |
| Mac | Set `KOL_MACOS_SIGN_IDENTITY` to the Developer ID Application identity and `KOL_NOTARY_PROFILE` to the Keychain profile for `notarytool`. Set `KOL_MACOS_INSTALLER_IDENTITY` to the Developer ID Installer identity for a PKG. Run `bash tools/package-macos.sh build` on Apple silicon. |
| Inventory | The packaging commands generate CycloneDX JSON beside the installers. Generate the service inventory with `node tools/inventory.mjs service kol-service.cdx.json` from the root with the pinned Go toolchain. |

Replace development artifacts and their inventories in the draft with the signed build outputs. Test the signed packages, sign the final Mac feed and regenerate checksums before publishing. Never sign unreviewed source or ship private keys.
