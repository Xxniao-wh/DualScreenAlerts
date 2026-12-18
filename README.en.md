# DualScreenAlerts

See and act on Windows notification banners while working on a second monitor. Hover over the mirror, wait for the real banner to move into place, then click the notification or use its existing actions. Inline reply is available only when the sending app offers it.

**Windows 11 x64 · 20.5 KiB portable executable · GPL-3.0-only**

[中文](README.md) · [Measurements](BENCHMARKS.md) · [License](LICENSE)

## Quick start

1. Download `DualScreenAlerts.exe` from Releases or build it locally. Keep it in a stable location and double-click to run. The build is unsigned.
2. Open the blue tray icon and choose **Show a local test notification**. Hover over its mirror, then click the text after the handoff. A confirmation window indicates that the shell delivered the click.
3. Enable **Start at sign-in** if desired. The only extra file is a shortcut in the current user's Startup folder.

No installer, additional runtime or elevation is required. Run the program again to open its menu. Disable start at sign-in and exit before moving or deleting the executable. For an in-place update, exit and replace the executable at the same path.

## What to expect

- There is only one interactive Windows banner. On pointer entry the real window moves to that display and a live DWM thumbnail takes its old place. No click forwarding or keystroke capture is involved.
- Wait for positioning to finish. A fast click or touch can trigger only the handoff. Look at the banner before confirming any action. When Windows refuses a move, use the original.
- Turn off **Move original on hover** for view-only mode. Click to hide a copy. Pause before screen sharing. If the original is already on a shared display, dismiss it too. Both mode settings reset when the program exits.
- All system banners can appear on other screens, including private messages. The program has no network calls or notification database access and stores no message contents.
- Requires an extended desktop. The recognized shell titles are `新通知` and `New notification`. Custom app popups, taskbar flashing, suppressed notifications and notification history are outside its scope. Windows shell updates can affect compatibility.

## Build and check

Use Windows x64, PowerShell 7 and the official Zig 0.14.1 Windows archive.

```powershell
$zig = 'C:\tools\zig-x86_64-windows-0.14.1\zig.exe'
.\build.ps1 -Zig $zig
.\tests\checks.ps1 -Zig $zig
```

The portable binary is written to `dist\DualScreenAlerts.exe`. The shortcut tests use an isolated temporary directory. For timing and memory measurements see [BENCHMARKS.md](BENCHMARKS.md).
