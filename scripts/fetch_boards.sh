#!/bin/sh
# Downloads the KiCad demo boards used by the benchmark. They are not part of
# this repository because they carry KiCad's own license.
set -eu
out=${1:-build/boards}
base=https://gitlab.com/kicad/code/kicad/-/raw/9.0.0/demos
mkdir -p "$out"
for board in ecc83/ecc83-pp sonde%20xilinx/sonde%20xilinx complex_hierarchy/complex_hierarchy \
             pic_programmer/pic_programmer multichannel/multichannel_mixer interf_u/interf_u; do
  name=$(basename "$board" | sed 's/%20/_/g')
  for ext in kicad_pcb kicad_pro; do
    curl -fsSL --retry 3 "$base/$board.$ext" -o "$out/$name.$ext" &
  done
done
wait
ls "$out"/*.kicad_pcb
