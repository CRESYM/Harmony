"""Build, edit, load and save Harmony JSON cases from Python."""
from __future__ import annotations

import copy
import json
from pathlib import Path
from typing import Any, Iterable

from .catalog import component_template

DEFAULT_SIMULATION = {
    "title": "harmony_case",
    "output_directory": "./files",
    "frequency_range": {"start": 1.0, "end": 10000.0, "points": 200},
}


class Case:
    """A Harmony simulation file held in memory.

    The object is a thin wrapper around the JSON document (``case.doc``), so
    anything the file format supports can be set directly. Helper methods cover
    the common edits::

        case = Case.new("rlc_demo")
        case.add_bus("B1", pins=3)
        case.set_param("R_ohm", 10.0)
        case.add_component("resistor", "R1", values=["R_ohm"])
        case.connect("R1", "B1")
        case.add_computation("y_matrix", component_id="R1")
        case.save("rlc_demo.json")
    """

    def __init__(self, doc: dict | None = None, path: str | Path | None = None):
        self.doc: dict = doc if doc is not None else {
            "simulation": copy.deepcopy(DEFAULT_SIMULATION),
            "buses": [],
            "components": [],
            "computations": [],
        }
        self.path = Path(path) if path else None

    # ---------------------------------------------------------------- I/O
    @classmethod
    def new(cls, title: str = "harmony_case", **simulation: Any) -> "Case":
        case = cls()
        case.doc["simulation"]["title"] = title
        case.doc["simulation"].update(simulation)
        return case

    @classmethod
    def load(cls, path: str | Path) -> "Case":
        path = Path(path)
        return cls(json.loads(path.read_text(encoding="utf-8")), path)

    @classmethod
    def from_json(cls, text: str) -> "Case":
        return cls(json.loads(text))

    def to_json(self, indent: int = 2) -> str:
        return json.dumps(self.doc, indent=indent)

    def save(self, path: str | Path | None = None) -> Path:
        target = Path(path) if path else self.path
        if target is None:
            raise ValueError("no path given")
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(self.to_json() + "\n", encoding="utf-8")
        self.path = target
        return target

    def copy(self) -> "Case":
        return Case(copy.deepcopy(self.doc), self.path)

    # ---------------------------------------------------------- accessors
    @property
    def simulation(self) -> dict:
        return self.doc.setdefault("simulation", {})

    @property
    def buses(self) -> list[dict]:
        return self.doc.setdefault("buses", [])

    @property
    def components(self) -> list[dict]:
        return self.doc.setdefault("components", [])

    @property
    def computations(self) -> list[dict]:
        return self.doc.setdefault("computations", [])

    @property
    def parameters(self) -> dict:
        return self.doc.setdefault("parameters", {})

    def bus(self, bus_id: str) -> dict:
        for bus in self.buses:
            if bus["id"] == bus_id:
                return bus
        raise KeyError(f"bus '{bus_id}' not found")

    def component(self, comp_id: str) -> dict:
        for comp in self.components:
            if comp["id"] == comp_id:
                return comp
        raise KeyError(f"component '{comp_id}' not found")

    # ------------------------------------------------------------- edits
    def set_param(self, name: str, value: float) -> "Case":
        self.parameters[name] = float(value)
        return self

    def set_frequency_range(self, start: float, end: float, points: int) -> "Case":
        self.simulation["frequency_range"] = {"start": start, "end": end, "points": int(points)}
        return self

    def add_bus(self, bus_id: str, pins: int = 3, location: str = "AC1", enabled: bool = True) -> dict:
        if any(b["id"] == bus_id for b in self.buses):
            raise ValueError(f"bus '{bus_id}' already exists")
        bus = {"id": bus_id, "location": location, "pins": pins, "enabled": enabled}
        self.buses.append(bus)
        return bus

    def add_component(self, ctype: str, comp_id: str, template: bool = True, **fields: Any) -> dict:
        """Add a component. With ``template=True`` the catalogue default for
        ``ctype`` is used as a starting point; ``fields`` override it, and a field
        set to ``None`` is removed."""
        if any(c["id"] == comp_id for c in self.components):
            raise ValueError(f"component '{comp_id}' already exists")
        comp = component_template(ctype) if template else {"type": ctype}
        comp["id"] = comp_id
        for key, value in fields.items():
            if value is None:
                comp.pop(key, None)
            else:
                comp[key] = value
        self.components.append(comp)
        return comp

    def connect(self, comp_id: str, bus_id: str, terminal: int = 1) -> "Case":
        """Connect terminal ``terminal`` of a component to a bus."""
        comp = self.component(comp_id)
        self.bus(bus_id)  # raises if missing
        conns = list(comp.pop("connected_buses", []))
        if "connected_bus" in comp:
            conns.append(comp.pop("connected_bus"))
        conns = [c for c in conns if c.get("terminal", 1) != terminal]
        conns.append({"bus_id": bus_id, "terminal": terminal})
        conns.sort(key=lambda c: c.get("terminal", 1))
        if len(conns) == 1:
            comp["connected_bus"] = conns[0]
        else:
            comp["connected_buses"] = conns
        return self

    def remove(self, item_id: str) -> "Case":
        """Remove a bus (and its connections) or a component."""
        self.doc["components"] = [c for c in self.components if c["id"] != item_id]
        if any(b["id"] == item_id for b in self.buses):
            self.doc["buses"] = [b for b in self.buses if b["id"] != item_id]
            for comp in self.components:
                if comp.get("connected_bus", {}).get("bus_id") == item_id:
                    comp.pop("connected_bus")
                if "connected_buses" in comp:
                    comp["connected_buses"] = [c for c in comp["connected_buses"] if c["bus_id"] != item_id]
        return self

    def add_computation(self, ctype: str, **fields: Any) -> dict:
        calc = {"type": ctype, **fields}
        self.computations.append(calc)
        return calc

    def set_computations(self, computations: Iterable[dict]) -> "Case":
        self.doc["computations"] = [dict(c) for c in computations]
        return self

    # -------------------------------------------------------- validation
    def validate(self) -> list[str]:
        """Check the document against schema/harmony-input.schema.json.

        Returns a list of error messages (empty when valid). Requires the
        ``jsonschema`` package; for the authoritative check use
        :func:`harmony.validate` which runs ``Harmony --validate``.
        """
        from .schema import schema_errors

        return schema_errors(self.doc)

    def __repr__(self) -> str:
        title = self.simulation.get("title", "?")
        return (f"Case('{title}', buses={len(self.buses)}, components={len(self.components)}, "
                f"computations={len(self.computations)})")
