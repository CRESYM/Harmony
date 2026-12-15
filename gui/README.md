# Harmony web GUI

Browser-based network editor for Harmony: examples and tools in tabs on the left, the network diagram in the middle, live result plots on the right.

![Harmony web GUI](../docs/assets/web-gui/web-gui-run-results.png)

Windows: double-click `HarmonyGUI.bat` in the repository root. Linux/macOS: `./harmony-gui.sh`.
Both need the `harmony` conda environment from `environment.yml` (which installs `bindings/python`) and a built Harmony.
From an activated prompt the same is `python -m harmony gui` (opens http://127.0.0.1:8765).

The built page in `dist/` is served by `bindings/python/harmony/server.py`; Node.js is only needed to change the GUI:

```bash
npm install
npm run dev      # dev server on :5173, proxies /api to the Python server on :8765
npm run build    # rebuild dist/
```

User guide: [docs/manual/14-web-gui.md](../docs/manual/14-web-gui.md).
