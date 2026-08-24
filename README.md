# MT4 AutoTrading Emergency Manager v2 — Wine build (fixed)

This package fixes the previous MSVC errors:

- Removes `UNICODE` / `_UNICODE` definitions from the `.cpp`; the project file already supplies them.
- Removes conflicting Win32 control constants that are already defined by `commctrl.h`.
- Fixes the diagnostics call from `Diagnose(t)` to `Diagnose(t.hwnd)`.
- Uses `microsoft/setup-msbuild@v2` in GitHub Actions.

## Build on GitHub

1. Replace the files in your repository with this package.
2. Open **Actions**.
3. Run **Build MT4 AutoTrading Emergency Manager v2 (Wine)**.
4. Download `MT4_AutoTrading_Emergency_Manager-v2-windows-x64`.

## Run under Wine

First use diagnostics:

```bash
wine MT4_AutoTrading_Emergency_Manager.exe --diagnose
```

Then use dry-run:

```bash
wine MT4_AutoTrading_Emergency_Manager.exe --dry-run
```

Only after diagnostics and dry-run are correct:

```bash
wine MT4_AutoTrading_Emergency_Manager.exe --once
```

The manager is intended to run in the same Wine prefix and graphical desktop/session as MT4.

## Requested close sequence

AutoTrading ON -> turn OFF -> find Trade list -> close one position -> wait 5 seconds -> refresh -> repeat -> verify zero rows.

The program fails safe if it cannot identify the MT4 controls or cannot verify that a close reduced the position list.
