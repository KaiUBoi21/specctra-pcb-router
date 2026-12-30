# specctra-pcb-router

[![ci](https://github.com/KaiUBoi21/specctra-pcb-router/actions/workflows/ci.yml/badge.svg)](https://github.com/KaiUBoi21/specctra-pcb-router/actions/workflows/ci.yml)

![Rip-up and reroute converging on KiCad's interf_u demo board](docs/ripup.gif)

Multi-layer PCB autorouter in C++17 with no dependencies. It reads the Specctra `.dsn` files that KiCad exports and writes `.ses` files that KiCad imports. The animation shows a real ISA card with 200 connections: every net is routed first, overlaps included, then conflicting nets are ripped up until none remain.

## How it works

1. **Obstacles.** For each net class, the router marks every lattice point where a track or via would come too close to a pad, keepout, or board edge. Distances come from the exact pad shape. The limit includes a margin so that a whole step is legal when both of its ends are.
2. **Lattice.** The pitch is 100 or 127 um, aligned to whichever fits more pad centers. This lets a track fit between two DIP pins when only 32 um is spare.
3. **A\*.** Eight directions, octile distance as the bound, a cost per via, and alternating preferred directions per layer. A net grows as a tree, one pad at a time.
4. **Rip-up and reroute.** Overlaps are allowed at a price that rises each iteration, and contested points keep a history cost. This is the negotiated congestion scheme from the PathFinder FPGA router.
5. **Finish.** Nets that still conflict are removed and retried in the remaining space. Two more passes reroute each net to drop detours it no longer needs.
6. **Check.** A separate pass measures copper-to-copper distances without using the lattice, and traces connectivity.

A power layer that carries a plane is kept free of tracks, and surface pads reach it through vias.

## Build and run

```sh
cmake -S . -B build && cmake --build build -j
ctest --test-dir build --output-on-failure
./build/dsnroute board.dsn --svg board.svg
```

In the KiCad PCB editor, use File > Export > Specctra DSN, route, then File > Import > Specctra Session.

| Option | Effect |
|---|---|
| `-o FILE` | session output, default `DESIGN.ses` |
| `--svg FILE` | draw the result |
| `--frames PREFIX` | draw every iteration |
| `--grid UM` | lattice pitch |
| `--via-cost UM` | track length worth one via, default 5000 |
| `--iterations N` | rip-up limit, default 60 |

The exit code is 0 only when every connection is routed without violations.

## Validation

`scripts/kicad_roundtrip.py` strips the tracks from a board, exports it, routes it, imports the session, refills the pours, and runs KiCad's own DRC. These are demo boards from the KiCad 9.0.0 source, next to their original layouts:

| Board | Connections | Time | Vias (original) | Track (original) | New DRC errors | Weak thermals | Unconnected |
|---|---|---|---|---|---|---|---|
| complex_hierarchy | 112 of 112 | 0.35 s | 2 (0) | 1339 mm (1266 mm) | 0 | 0 | 0 |
| ecc83-pp | 20 of 20 | 0.03 s | 0 (0) | 250 mm (211 mm) | 0 | 0 | 0 |
| interf_u | 200 of 200 | 13.08 s | 79 (84) | 4521 mm (5101 mm) | 0 | 3 | 0 |
| multichannel_mixer | 200 of 200 | 3.84 s | 42 (29) | 2311 mm (1959 mm) | 0 | 1 | 0 |
| pic_programmer | 125 of 125 | 1.13 s | 6 (6) | 1914 mm (1746 mm) | 0 | 0 | 0 |
| sonde_xilinx | 66 of 66 | 0.31 s | 5 (3) | 673 mm (638 mm) | 0 | 0 | 0 |

- **New DRC errors** counts shorts, clearance, width, via, hole, edge, and dangling-track errors that the unrouted board did not have.
- **Weak thermals** are pads where tracks cut the ground pour down to one spoke. Those pads also have a track, so nothing is disconnected.
- **Track length** is longer than the original on five of six boards. The router connects ground pads with tracks and does not rely on the pour. Pads are also joined in greedy order, not as a minimal Steiner tree.
- Times are from an Apple silicon laptop with four boards running at once.

KiCad leaves copper text and drawings out of its DSN export, so no external router can see them. The script covers them with keepouts first. When exporting by hand, do the same or keep text off copper layers.

```sh
scripts/fetch_boards.sh build/boards
KICAD_PYTHON scripts/kicad_roundtrip.py build/dsnroute build/boards/*.kicad_pcb
```

`KICAD_PYTHON` is the interpreter with the `pcbnew` module. On macOS it is inside `KiCad.app/Contents/Frameworks/Python.framework`.

## Limitations

- Existing tracks are ignored, because importing a session replaces them all.
- Through vias only. No blind or buried vias, differential pairs, or length matching.
- One width per net class, with no neck-down at fine-pitch pads.
- Memory grows with board area divided by pitch squared. A 160 x 100 mm board uses about two million lattice points.
