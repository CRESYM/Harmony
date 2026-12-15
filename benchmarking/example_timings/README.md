# Run times of the C++ examples

Case data: the C++ examples themselves (`src/examples/`); this benchmark measures time only and has no reference data.

Wall-clock time of `Harmony --cpp <name> --no-plot` (new process each, start-up included), one run each, for all
56 examples of `Harmony --list-cpp` (the OPF examples with the default solver order, Clarabel first),
7 Dec 2026, Windows, 12 logical cores, idle machine. Total 86.5 s; `dqsym_p2p_hvdc` 27.2 s, `ieee118` 22.2 s,
every other example below 6 s.

```bash
python -m harmony benchmark benchmarking/example_timings
```

![timings](results/timings.svg)

Table: [results/summary.md](results/summary.md).
