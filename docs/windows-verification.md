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

During an actual recording, run `kol recording status --json` from a
second terminal. At 150%, check `data.overlayDisplay` for `dpi` 144,
`perMonitorV2` true and matching `framePixels` and `windowPixels`.
Both device pixel ratios should be 1.5 at this scale. Compare the live
window with the preview. A forced Qt scale factor only tests raster sizing.

On a 3840 × 2160 Windows 11 VM at 150%, a separate per-monitor-aware
observer measured the visible dictation window during a microphone test.
The compatibility case launched only the test process with GDI scaling.

| Build | Launch | Window DPI | Per-monitor v2 | Physical client |
| --- | --- | ---: | --- | --- |
| 4.2.4 | Normal | 144 | Yes | 363 × 93 |
| 4.2.4 | GDI scaling | 96 | No | 363 × 93 |
| 4.2.5 candidate | Normal | 144 | Yes | 363 × 93 |
| 4.2.5 candidate | GDI scaling | 144 | Yes | 363 × 93 |

Check the library as well as the live overlay. With `__COMPAT_LAYER` set
to `GDIDPISCALING DPIUNAWARE` for both processes, the 4.2.5 candidate's
overlay reported 144 DPI but its separate library reported 96 DPI. On
the same 4K VM, the library drew in the upper left and left the rest
of the window blank. Since the 4.2.6 candidate, both processes request per-monitor DPI
before starting Qt. The installer test checks the actual library window
on a normal launch and a preloaded launch with compatibility scaling.
On the VM, verify the library fills the frame and a click lands on the
visible control in both cases. Keep the compatibility override local to
the test process.

In both candidate launches the application also reported a 363 × 93
backing image and a device pixel ratio of 1.5. The test reproduces the
window's scaling mode. It does not explain how that mode was selected on
the original machine.

Open **Link settings**. On a fresh profile, all rows except style,
animation color and motion source should be checked. **Timer delay**
explains why it applies only while recording. Clear all, apply, and give
Loading different values. Reopen the picker, select just **Layout**, keep
Loading, then apply. Verify the other settings stay separate. Edit from
Recording, restart and unlink just Shape. The displayed values should stay
the same until the next edit. Repeat with individual advanced settings,
all settings and the opposite source. Check that **Copy once** preserves
the existing links, and the resize and reset columns align on both tabs.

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
  without an accessible text range. Test the default **Keep transcript on clipboard**
  after paste, send and blocked input. Turn it off to check restoration of
  text and a 4K bitmap. Verify key release, a foreground Kol
  window, recovery and the next dictation. Count a paste only when the
  target receives the expected text exactly once.
- Repeat with an empty clipboard and with only the Windows OLE owner
  records `DataObject` and `Ole Private Data`. The 4.2.6 candidate paused
  every paste in the latter state on the Windows 11 VM. With retention off,
  both cases must leave the clipboard empty after confirmed delivery. A virtual file alone should allow
  ordinary paste and leave the transcript on the clipboard. Adding a
  protected marker must preserve the item and send no keystrokes.
- Repeat F3 start and stop with a terminal that reads immediately, after
  440 ms and after 940 ms. Read the clipboard from a second process first
  in one case. Check that a newer user copy survives, a missing read allows
  the queue to proceed and **Copy last text** copies the last saved result without
  sending Ctrl+V. The timing diagnostics should contain no clipboard data.
- With a reader that opens the clipboard without a window, check that the
  overlay finishes promptly while `clipboardOfferPending` remains true.
  Only the restoration option should set `clipboardRestorePending`.
  Queue another paste, cancel it, then dictate again. Verify the latest
  transcript stays on the clipboard and a newer user copy always wins.
- With **Check clipboard availability before pasting** on (the default), hold
  the clipboard after publication for 150 ms. Test paste and auto-send.
  Verify at least two retries before one Ctrl+V. Keep it locked for a full
  second and verify neither Ctrl+V nor Enter is sent. Disable the check and
  verify the separate clipboard read setting still works.
- With **Wait for paste before pressing Enter** on, verify a
  slow target receives one Ctrl+V and then Enter after reading the clipboard.
  An unknown reader or no read within 1.5 seconds should skip Enter without
  pausing the queue. A clipboard read cannot prove the editor inserted text.
  With the setting off (the default), verify Enter follows Ctrl+V after
  about 220 ms even without a detectable read. Destination checks still apply.
- In an installed build, use a local test provider and Windows Terminal
  with a text prompt that never executes input. Test tray only, Settings
  behind the terminal and Kol in front. Ordinary dictation should insert
  exactly once without Enter. A foreground Kol window should leave the
  clipboard alone. Enable **Pause when Kol has focus** to test manual retry.
- Verify that holding Escape during recording has no effect by default.
  Assign it to **Cancel dictation** with a 600 ms hold. Check a short tap,
  a full hold, removal and the screenshot picker. Test an ordinary function
  key and a modified key with a delay. Releasing the modifier early must
  cancel activation. Long presses must trigger only once.
- Set one key to **Start, then stop and send**. Check the idle and
  recording actions and test Enter only in a disposable input. Reassign
  the recording action to **Stop dictation** and check that Enter stops.
- `windows_update_test` runs a local PowerShell helper through Native and
  Git Bash and checks its parent, argument and exit result. The managed
  setup test also checks sign-in disabled, paths with spaces, shortcut
  migration, upgrade, restart and activity during a download. Leave
  execution policy in place.
