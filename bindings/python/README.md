# harmony (Python)

Python interface to the Harmony toolbox and the server behind the web GUI.

Installed by `conda env create/update -f environment.yml` (editable). Without conda: `pip install -e bindings/python[schema]`.
Harmony is found automatically in `build/Release` or `build`; set `HARMONY_EXE` only if it lives elsewhere.

```python
import harmony
run = harmony.run("src/examples/json/passives_rlc.json", overrides={"R_ohm": 12})
y = run.check().result("R1")          # FrequencyResponse: y.frequency, y.values[k, i, j]
```

`python -m harmony validate|run|read|gui …` — see [docs/manual/13-scripting.md](../../docs/manual/13-scripting.md) and [14-web-gui.md](../../docs/manual/14-web-gui.md).

Tests: `python -m pytest bindings/python/tests` (set `HARMONY_EXE` to include runs of the real executable).
