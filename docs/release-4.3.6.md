# Kol 4.3.6

## Windows

- Kol brings the dictation overlay back into view if it slips behind the foreground app.
- Kol checks clipboard availability before pasting. If the clipboard stays locked for about half a second, Kol skips both paste and Enter. It sends Ctrl+V at most once.
- With auto-send enabled, Kol now waits 220 ms after Ctrl+V by default. Slow apps may receive Enter before the paste finishes. To require a confirmed clipboard read, enable **Settings → Shortcuts → Wait for paste before pressing Enter**.

## Shortcuts and overlay

- Assign **Reverse rule** to toggle auto-send while recording or processing. Recording continues until you stop it.
- When a temporary auto-send override expires, the next matching recording briefly shows the restored Enter setting.
- Long shortcut assignments wrap in Settings.

## Installation

- For a fresh per-user Windows install with the public PowerShell script, include `-InstallScope User`. Machine-wide PowerShell installation requires a publisher-signed package from IT.
- The optional standalone workbench updates `ws` to 8.23.4.
