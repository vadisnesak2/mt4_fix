Final compile fix:
- Diagnose() takes HWND, not Terminal.
- Replaced mt4.hwnd with mt4.
- Replaced mt4.title with GetWindowTitle(mt4).
- Replaced FindListViews(mt4.hwnd) with FindListViews(mt4).
The C3536/C2109 `lists` diagnostics were cascading from the invalid HWND member access.
