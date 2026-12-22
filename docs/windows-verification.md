# Windows desktop checks

Use a disposable Windows profile and synthetic text. The clipboard and
desktop tests change focus, replace clipboard contents and send input.
Use a silent virtual input for capture tests. The release workflow runs
the desktop tests on a fresh Windows runner.

## Settings and scrolling

Set Windows to 3840 × 2160 at 150% scaling. Under **Bluetooth & devices →
Mouse**, set scrolling to two lines at a time. Open **Settings → Dictation**,
expand **Microphone startup** and scroll back to the top. With the pointer
on a label, turn the wheel one notch. Return to the top and repeat with
eight rapid notches. Repeat over a control and in the right pane of
**Appearance → Style overlay** with **Advanced** open. Keep the preview
running and leave enough room to scroll. Check the same movement in a
standard Windows list.

`settings_window_test` loads the application’s QML with a local test bridge.
It sends Windows wheel input, logs the event delivered to the window and
pairs the synchronized scroll position with Qt’s frame swaps. Compare
the first and last changed frames, the settled position and the Windows
list’s top row. A frame swap measures Qt’s presentation time. It cannot
measure the physical panel’s latency.

In a Windows 11 VM at those settings, a single emulated USB wheel notch
moved both pages 72 physical pixels. With eight notches 15 ms apart,
4.2.2 moved Dictation 235 pixels and the overlay pane 200 pixels. The
fixed build moved each page 576 pixels and held that position. A native
Windows list advanced two rows and sixteen rows respectively. This tests
Windows input delivery through a VM. Repeat with physical hardware when
checking a specific mouse or driver.

In a [Windows runner comparison](https://github.com/DovieW/kol/actions/runs/51117551671)
at 150% with two lines per notch, the first changed frame and the settled
distance showed how much motion was being lost during the eight turns.
Times are from that run and vary with the host.

| Page | Wheel handling | First frame (logical px) | Settled (logical px) | First / last changed frame (ms) |
| --- | --- | ---: | ---: | ---: |
| Dictation | Qt default | 108 | 156 | 33 / 352 |
| Dictation | Kol | 384 | 384 | 20 / 160 |
| Overlay | Qt default | 162 | 210 | 75 / 455 |
| Overlay | Kol | 384 | 384 | 34 / 174 |

## Overlay, previews and links

Use a 100% Capsule with Twin peaks, Forest and 35% smoothness for Recording.
Select Comet trails for Loading. Compare the illustrated cards, the large
preview, **Pop out** and a live microphone test at native screenshot size.
A brief pass over the preview should leave the waveform visible. Hover
deliberately, then move away, switch tabs or leave the window. The controls
should fade away. Test the live overlay separately. Pop out ignores clicks.

The Windows job saves synthetic PNGs in `synthetic-overlay-samples` and
logs provider requests, returned image sizes, painted bounds and the live
backing store at four Qt scale factors. At 150%, a 242 × 62 logical frame
should be 363 × 93 physical pixels at an integer origin. Qt already scales
the provider request. In the same run both idle and hover images requested,
returned and painted 363 × 93 pixels. The two style cards used 150 × 33
pixels each. The live window reported a device pixel ratio of 1.5 and a
363 × 93 backing image.

Leave **Pop out** active while changing Windows scaling from 150% to
125% and back. Check the width, height and distance from the taskbar
after each change. For a mixed-DPI setup, also move the open window
between displays and recheck the live overlay on each display.

Use **Link settings** to keep Loading’s background and border colors.
Check that the two styles and their border widths can still differ. Use
**Link styles**, choose a side, edit from the other tab, reopen the editor
and check the setting again. Unlinking should preserve the displayed value.
**Copy once** should leave independent styles independent. Check the chain,
resize and reset columns on both tabs, including rows with hidden buttons.

## Microphone startup

With all startup options off, **Run benchmark** should explain that the
configurations match. Enable keep-warm and pre-roll. Run the benchmark,
stop it, then let a complete run finish. Check first and repeat medians,
stream reuse and pre-roll. Try **Compare formats** separately. Confirm the
microphone is released, settings are unchanged and no history or audio
has been saved. The Linux integration test clicks through the window to
the resident process and a private virtual microphone.

## Paste, shortcuts and updates

- `windows_paste_test` sends one Ctrl+V to a separate editor and a target
  without an accessible text range. It checks clipboard restoration with
  text and a 4K bitmap, key release, blocked input, a foreground Kol
  window, recovery and the next dictation. Count a paste only when the
  target receives the expected text exactly once.
- In an installed build, use a local test provider and Windows Terminal
  with a text prompt that never executes input. Test tray only, Settings
  behind the terminal and Kol in front. Ordinary dictation should insert
  exactly once without Enter. A foreground Kol window should pause paste.
  Return to the prompt, retry once and repeat with a new dictation.
- Set one key to **Start, then stop and send**. Check the idle and
  recording actions and test Enter only in a disposable input. Reassign
  the recording action to **Stop dictation** and check that Enter stops.
- `windows_update_test` runs a local PowerShell helper through Native and
  Git Bash and checks its parent, argument and exit result. The managed
  setup test also checks sign-in disabled, paths with spaces, shortcut
  migration, upgrade, restart and activity during a download. Leave
  execution policy in place.
