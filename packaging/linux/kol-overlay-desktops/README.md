# Keep the recording overlay on all Plasma desktops

On KDE Plasma 6 Wayland, a pending dictation can leave the floating panel on the desktop where it appeared. The next recording can reuse that panel while you are on another desktop. This optional KWin script pins Kol’s layer 9 panel across desktops. The main library window stays on its own desktop.

Kol now applies this automatically on Plasma Wayland. Check **Settings → Appearance → Recording overlay** for a warning if Plasma cannot confirm it. The standalone script is a fallback for older builds.

From the Kol repository, run these commands as the signed-in Plasma user.

```sh
kpackagetool6 --type KWin/Script --install packaging/linux/kol-overlay-desktops
kwriteconfig6 --file kwinrc --group Plugins --key kol-overlay-desktopsEnabled true
qdbus6 org.kde.KWin /KWin reconfigure
qdbus6 org.kde.KWin /Scripting org.kde.kwin.Scripting.isScriptLoaded kol-overlay-desktops
```

The last command should return `true`. To test without using the microphone, run `kol overlay example --open true --apply`, switch desktops, then run `kol overlay example --open false --apply`.

To remove the script, disable it in System Settings → Window Management → KWin Scripts, then run `kpackagetool6 --type KWin/Script --remove kol-overlay-desktops`.
