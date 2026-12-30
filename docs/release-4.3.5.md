# Kol 4.3.5

## Dictation

- Hover over the overlay during transcription or cleanup to change auto-send for that dictation until paste begins. The same app or site timer applies during recording and loading.
- On Plasma Wayland, Kol can paste through `wl-clipboard` if KDE’s clipboard service disappears. Kol checks the clipboard contents before sending the paste shortcut.
- New profiles allow Enter after switching apps when a rule or the overlay requests it. Automatic Enter remains opt-in. Focus protection takes priority.
- Windows adds a space between dictations in the same field within one minute by default. Existing saved preferences are preserved.
- Pasted transcripts stay on the clipboard by default for manual recovery. Windows waits for a clipboard read before sending Enter by default. A read cannot guarantee that the editor inserted the text.
- Choose shortcut keys on screen, set hold times in milliseconds and reverse the Enter rule for a single dictation. Escape cancellation requires a shortcut.
- Compare microphones faster, configure error alerts and delete dictations shorter than 30 seconds without confirmation.

## Security and deployment

- For a fresh Windows install with the public PowerShell script, add `-InstallScope User`. Machine-wide PowerShell installation requires a publisher-signed package from IT.
- General command-line access starts off. Enable it in Settings → Features or pass `-Cli On` during Windows setup for integrations that need it.

- Retained speech uses Ogg Opus compression. Kol releases active microphones on session lock.
- Managed installations support feature policies, authenticated per-user exceptions and externally managed updates. Deploy the matching configuration service for these controls.
- Desktop packages exclude the Bun runtime. Build checks cover dependency age and integrity, static analysis and component inventories.
- Review the [cybersecurity assessment](https://github.com/DovieW/kol/blob/v4.3.5/docs/cybersecurity-assessment.md) and [deployment guide](https://github.com/DovieW/kol/blob/v4.3.5/docs/managed-deployment.md) before rollout. The assessment documents shared gateway attribution risk and outstanding validation. Verify package signing and platform approval independently before managed deployment.
