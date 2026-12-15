"""The network of a CSV-backed OPF case as OPF-style tables (web GUI: network view before the run)."""
from pathlib import Path

import pytest

from harmony.csv_case import csv_case_tables

DATA = Path(__file__).resolve().parents[3] / "src" / "data"


@pytest.mark.skipif(not (DATA / "ieee9_bus_ac.csv").exists(), reason="src/data not found")
def test_ieee9_with_point_to_point_link():
    t = csv_case_tables(DATA, "ieee9", "hvdc2ptp")
    assert set(t) == {"opf_ac_buses", "opf_ac_branches", "opf_generators", "opf_dc_buses", "opf_dc_branches",
                      "opf_converters"}
    bus = t["opf_ac_buses"]["columns"]
    assert len(bus["bus"]) == 9 and bus["bus"][:3] == [1, 2, 3]
    assert len(t["opf_ac_branches"]["columns"]["from"]) == 9
    assert len(t["opf_dc_buses"]["columns"]["bus"]) == 4
    assert len(t["opf_converters"]["columns"]["dc_bus"]) == 4
    # generation per bus is the sum of the in-service generators at that bus
    gen = t["opf_generators"]["columns"]
    assert sum(bus["pg_mw"]) == pytest.approx(sum(gen["pg_mw"]))
    # same shape as a run's tables: name, kind and columns
    for name, table in t.items():
        assert table["name"] == name and table["kind"] == name and isinstance(table["columns"], dict)


@pytest.mark.skipif(not (DATA / "ieee9_bus_ac.csv").exists(), reason="src/data not found")
def test_ac_only_and_missing_files():
    t = csv_case_tables(DATA, "ieee9", None)
    assert "opf_ac_buses" in t and "opf_dc_buses" not in t
    assert csv_case_tables(DATA, "no_such_case", "") == {}
