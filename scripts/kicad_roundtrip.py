"""Autoroute KiCad boards and let KiCad judge the result.

usage: KICAD_PYTHON scripts/kicad_roundtrip.py build/dsnroute BOARD.kicad_pcb... [--out DIR]

Run with the Python that ships with KiCad, because it needs the pcbnew module.
For each board: remove all tracks, export .dsn, route, import the .ses, refill
zones, and run kicad-cli DRC. The same DRC on the unrouted board shows which
violations were there before routing. The source board is never modified.
"""

import argparse
import json
import re
import shutil
import subprocess
import sys
import tempfile
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

ELECTRICAL = {"clearance", "shorting_items", "tracks_crossing", "hole_clearance", "hole_to_hole", "copper_edge_clearance",
              "track_width", "via_diameter", "annular_width", "drill_out_of_range", "track_dangling", "via_dangling",
              "diff_pair_gap_out_of_range", "items_not_allowed", "isolated_copper"}
# A pour reached this pad with too few spokes. Every pad also has a track, so
# the net stays connected.
THERMAL = "starved_thermal"


def tool():
    mac = Path("/Applications/KiCad/KiCad.app/Contents/MacOS/kicad-cli")
    found = shutil.which("kicad-cli") or (str(mac) if mac.exists() else None)
    return found or sys.exit("kicad-cli not found")


def pcbnew_step(step, *paths):
    # Each pcbnew session gets its own process. The module keeps global state and
    # does not release boards.
    r = subprocess.run([sys.executable, __file__, f"--{step}", *map(str, paths)], capture_output=True, text=True, check=False)
    lines = [line for line in r.stdout.splitlines() if line.startswith("{")]
    if r.returncode or not lines:
        sys.exit(f"{step} failed for {paths[0]}\n{r.stdout}{r.stderr}")
    return json.loads(lines[-1])


def summary(board):

    tracks = [t for t in board.GetTracks() if t.GetClass() != "PCB_VIA"]
    return {"length": sum(t.GetLength() for t in tracks) / 1e6, "vias": len(board.GetTracks()) - len(tracks)}


def strip(source, target, dsn):
    import pcbnew

    board = pcbnew.LoadBoard(source)
    original = summary(board)
    for item in list(board.GetTracks()):
        board.Delete(item)
    # Teardrops belong to the tracks that were just removed.
    for zone in [z for z in board.Zones() if z.IsTeardropArea()]:
        board.Delete(zone)
    board.BuildConnectivity()
    pcbnew.ZONE_FILLER(board).Fill(board.Zones())
    pcbnew.SaveBoard(target, board)
    # These edits only shape the DSN file, so they come after the save.
    honor_board_minimums(board)
    guard_copper_graphics(board)
    if not pcbnew.ExportSpecctraDSN(board, dsn):
        sys.exit("DSN export failed")
    print(json.dumps(original))


def honor_board_minimums(board):
    """The export writes net class sizes even where the board setup forbids them."""
    rules = board.GetDesignSettings()
    c = rules.m_NetSettings.GetDefaultNetclass()
    c.SetTrackWidth(max(c.GetTrackWidth(), rules.m_TrackMinWidth))
    c.SetClearance(max(c.GetClearance(), rules.m_MinClearance))
    c.SetViaDiameter(max(c.GetViaDiameter(), rules.m_ViasMinSize, c.GetViaDrill() + 2 * rules.m_ViasMinAnnularWidth))


def guard_copper_graphics(board):
    """The export omits text and drawings on copper, so cover them with keepouts."""
    import pcbnew

    items = list(board.GetDrawings())
    for footprint in board.GetFootprints():
        items += [*footprint.GraphicalItems(), *footprint.GetFields()]
    for item in items:
        if not item.IsOnCopperLayer() or (hasattr(item, "IsVisible") and not item.IsVisible()):
            continue
        box = item.GetBoundingBox()
        area = pcbnew.ZONE(board)
        area.SetIsRuleArea(True)
        area.SetDoNotAllowTracks(True)
        area.SetDoNotAllowVias(True)
        area.SetLayer(item.GetLayer())
        outline = area.Outline()
        outline.NewOutline()
        for x, y in ((box.GetLeft(), box.GetTop()), (box.GetRight(), box.GetTop()),
                     (box.GetRight(), box.GetBottom()), (box.GetLeft(), box.GetBottom())):
            outline.Append(x, y)
        board.Add(area)


def merge(stripped, ses, target):
    import pcbnew

    board = pcbnew.LoadBoard(stripped)
    if not pcbnew.ImportSpecctraSES(board, ses):
        sys.exit("SES import failed")
    board.BuildConnectivity()
    pcbnew.ZONE_FILLER(board).Fill(board.Zones())
    pcbnew.SaveBoard(target, board)
    print(json.dumps(summary(board)))


def drc(board):
    report = board.with_suffix(".drc.json")
    subprocess.run([tool(), "pcb", "drc", "--format", "json", "--severity-all", "-o", report, board], capture_output=True, check=True)
    data = json.loads(report.read_text())
    return Counter(v["type"] for v in data["violations"] if v["type"] in ELECTRICAL | {THERMAL}), len(data["unconnected_items"])


def evaluate(router, source, out):
    name = source.stem
    stripped, routed = out / f"{name}.unrouted.kicad_pcb", out / f"{name}.routed.kicad_pcb"
    dsn, ses = out / f"{name}.dsn", out / f"{name}.ses"
    project = source.with_suffix(".kicad_pro")
    for board in (stripped, routed):
        if project.exists():
            shutil.copy(project, board.with_suffix(".kicad_pro"))
    original = pcbnew_step("strip", source, stripped, dsn)
    log = subprocess.run([router, dsn, "-o", ses, "--svg", out / f"{name}.svg"], capture_output=True, text=True, check=False)
    if log.returncode == 2:
        sys.exit(log.stderr)
    done, total, seconds = re.search(r"routed (\d+) of (\d+) connections in ([\d.]+) s", log.stdout).groups()
    result = pcbnew_step("merge", stripped, ses, routed)
    before, _ = drc(stripped)
    after, open_items = drc(routed)
    added = after - before
    thermal = added.pop(THERMAL, 0)
    row = (f"| {name} | {done} of {total} | {seconds} s | {result['vias']} ({original['vias']}) | "
           f"{result['length']:.0f} mm ({original['length']:.0f} mm) | {sum(added.values())} | {thermal} | {open_items} |")
    return row, added, open_items


def main():
    if sys.argv[1:2] == ["--strip"]:
        return strip(*sys.argv[2:])
    if sys.argv[1:2] == ["--merge"]:
        return merge(*sys.argv[2:])
    parser = argparse.ArgumentParser(usage=__doc__)
    parser.add_argument("router", type=Path)
    parser.add_argument("boards", type=Path, nargs="+")
    parser.add_argument("--out", type=Path)
    args = parser.parse_args()
    out = args.out or Path(tempfile.mkdtemp())
    out.mkdir(parents=True, exist_ok=True)
    with ThreadPoolExecutor(4) as pool:
        results = list(pool.map(lambda b: evaluate(args.router.resolve(), b, out), args.boards))
    print("| Board | Connections | Time | Vias (original) | Track (original) | New DRC errors | Weak thermals | Unconnected |")
    print("|---|---|---|---|---|---|---|---|")
    for row, _, _ in results:
        print(row)
    for board, (_, added, _) in zip(args.boards, results):
        if added:
            print(f"{board.stem}: {dict(added)}")
    return int(any(added or open_items for _, added, open_items in results))


if __name__ == "__main__":
    sys.exit(main())
