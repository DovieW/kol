# Release management

Built-in updates are available from Kol 4.3.0 on Windows and Apple silicon Macs. The machine deployment and feature policy controls described here require the new client and service. On Linux, install the release package with your package manager. Kol still shows the version and organization minimum there.

For Program Files installations and Macs managed through MDM, follow
[managed deployment](managed-deployment.md). The desktop defers to the IT
agent when external updates are enabled. The schedule below applies to
the built-in updater. General CLI commands require `featureCli` access.

## Inspect and update a computer

Open **Settings → Appearance → Startup and updates** to see the installed version, revision, channel, last result and any available previous version. Choose **Check now** to queue an update. Save edits and let Kol return to the tray. Kol checks for idle before installation. Starting a recording during the download defers installation. An organization can pause upgrades or set a channel. A minimum version leaves dictation available.

The same controls work from a terminal. Commands that schedule an update need the running packaged desktop. Check the returned JSON for the queued action and check the version again after restart.

```sh
kol update status --json
kol update channel --channel stable --apply --json
kol update check --apply --confirm --json
```

**Windows per-user installations** use the installed PowerShell helper. Stable downloads use the release checksum manifest. A private release source must expose the same stable assets over HTTPS. Preview uses the most recent successful master CI artifact with a verified digest. Windows setup accepts `-UpdateChannel Stable` or `-UpdateChannel Preview` to persist the preference. `-Preview` by itself chooses the package for one setup run. To inspect or replace the Windows mirror use

```sh
kol update status --content --json
kol update source --url https://downloads.example.org/kol --apply --confirm --json
kol update source --reset --apply --confirm --json
```

**macOS** supports an initial installation from a DMG or a managed PKG. For the DMG, copy Kol to Applications and launch that copy. Kol uses Sparkle for signed feeds and signed downloads. The preview channel also accepts signed preview versions when published. Production builds require Developer ID and notarization. macOS can ask for permissions again after an update or restore.

## Roll out a release

1. Expose `GET /v1/updates` through the same HTTPS proxy as `GET /v1/config`. Upgrade the [Compose service](../service/README.md) first. An older service can continue serving settings.
2. In its private `.env` set `KOL_UPDATE_RECOMMENDED=4.3.0`, `KOL_UPDATE_CHANNEL=stable`, `KOL_UPDATE_ROLLOUT=10` and `KOL_UPDATE_PAUSED=false`. Recreate it with `docker compose up -d --wait`. A blank channel honors the local choice. The recommended version is a reporting target. The channel supplies the actual package.
3. Inspect **Releases** and **Errors** through the administrator tunnel. Check last contact, installed revisions and recovery rates. Raise rollout to 50 and then 100 when the results look good. Each installation keeps its original 0–99 cohort. A rollout of 10 includes cohorts 0–9.
4. Set `KOL_UPDATE_MINIMUM` only when the version is ready for everyone. A computer below that version sees a warning and gets priority at the next idle opportunity even outside the cohort. Pauses, rollback holds and disabled automatic updates still apply. Leave the minimum empty to remove it.
5. To halt automatic distribution, set `KOL_UPDATE_PAUSED=true` and recreate the service. Allow time for clients to refresh policy. Offline computers use cached policy. The pause applies to the built-in updater and the managed Windows update helper. The helper uses a machine cohort, checks current policy on each managed run and accepts stable releases only. Direct installer and MDM deployments have their own scheduling controls.

The policy endpoint never specifies an executable or download URL. Check `kol update status --json` for `policyPending`, `policyChecked`, `eligible`, `belowMinimum`, `pinned` and `previous`. Eligibility only describes the release policy. The package must also support updating, and the desktop must be idle.

## Restore a previous build

Pause a bad rollout first. For external updates, use the IT deployment system and a previously approved package. Confirm that its settings and data formats are compatible before restoring it. For a built-in updater, choose **Previous version → Restore** or run

```sh
kol update rollback --apply --confirm --json
```

Kol keeps one previous verified package or app bundle when available. Windows can reuse the verified cached installer for 4.2.22 or later. Older builds cannot read the current startup preferences. It verifies the restore point again before replacing the running application. A missing or damaged copy requires a manual installation. Allow outstanding enrollment and active work to finish first. The restore replaces the application. Settings, audio and history remain in the current data directory. Back up that directory before going back across a data format change.

Kol holds updates after a rollback. When the fixed release is available, use **Resume updates** or `kol update resume --apply --json` and check the Automatic updates switch. Older Windows releases lack these controls. Use the [Windows setup command](windows-setup.md#update-an-existing-installation) to move forward from an older release.

## Publish a signed update

CI creates a development draft. For managed distribution replace the EXE,
PowerShell bootstrap, DMG and their inventories with the corresponding
[production build outputs](managed-deployment.md#production-packaging).
Include the signed PKG for MDM if used. Sign the final DMG for Sparkle
after notarization and regenerate `SHA256SUMS` over the final artifacts.

Keep the signing seed in a private, backed-up file accessible only to its owner. The default path is `~/.local/share/kol-release/sparkle.key`. Set `KOL_SPARKLE_KEY_FILE` for another location. Only `packaging/macos/sparkle-public.key` belongs in the repository. Keep the signing file outside CI and release artifacts. A replacement public key needs a planned migration for existing clients.

1. Verify all platform jobs on the release commit. Push the matching annotated version tag, wait for **Stage release**, and download its draft assets into an empty directory. Verify every digest in `SHA256SUMS` before signing.
2. Run the signing tool locally from the tagged source, using the unchanged DMG filename. The tool signs the DMG and its feed. It checks the signatures against the public key in the app.

```sh
node tools/sign-macos.mjs --test
node tools/sign-macos.mjs --sign artifacts/kol-4.3.0-macos-arm64.dmg
node tools/sign-macos.mjs --verify artifacts/kol-4.3.0-macos-arm64.dmg
```

3. To offer a newer signed preview as well, supply its release DMG as the second file to both commands. The referenced tag and asset must be downloadable by clients. Keep stable first.
4. Upload `appcast.xml` next to the stable DMG in the draft and include its digest in `SHA256SUMS`. Download the draft assets again and verify the manifest and feed. Publish the stable release as latest. Confirm that `https://github.com/DovieW/kol/releases/latest/download/appcast.xml` serves the verified file.

The package tests also exercise the signing format with Sparkle's own signature verifier using a temporary key. The release key stays on the signing computer.
