# PCB development

The KiCad project files and the project-local symbol library are the hardware
sources. Edit the schematic in KiCad, update the PCB with `F8`, and route or
refill zones in the PCB Editor.

KiCad 10 and Python 3.11 or newer are required. On macOS the exporter finds KiCad in
`/Applications/KiCad`; elsewhere, put `kicad-cli` on `PATH` or set
`KICAD_CLI`.

From this directory:

```sh
make check
make manufacturing
```

`make check` verifies the pin assignments below, then runs schematic ERC and
PCB DRC, including schematic/PCB parity. Pin mismatches and error-level KiCad
violations block export. Reports stay in `manufacturing/reports/`, including
when a check fails. Review warnings in KiCad before export.

## Pin assignments

The checker compares two fresh KiCad exports against [pinout.toml](pinout.toml).
The schematic netlist supplies symbol functions and connections. The PCB
IPC-2581 export supplies the nets on numbered copper pads. The comparison runs
offline and writes a per-pin table to `manufacturing/reports/pinout.md`.

The table covers U1–U5, J1 and D1–D32. Each entry specifies the manufacturer's
pin function, expected board net and an optional KiCad name. For example,
U5 pin 4 must be VBIAS on `/+5V`. Calling it VIN would fail even though both
functions use the same rail. Unused pins must be isolated. Each LED data link
must join exactly the intended output and the next input.

For a new or changed part, follow the [independent audit](../AGENTS.md#independent-pin-audit)
and update the table by hand from the package drawing, pin table and intended
circuit. The checker flags uncovered U, J and D references. Verify physical
pad numbering, orientation and the cited datasheets separately before release.
The [TPS22975 postmortem](TPS22975-POSTMORTEM.md) includes reusable review prompts.
Run the regression tests from this directory with
`python3 -m unittest discover -s tools`.

## Manufacturing files

`make manufacturing` performs the checks and writes these upload-ready files
to `manufacturing/jlcpcb/`:

- `esp32-color-lamp-stand-gerbers.zip`
- `jlcpcb_bom.csv`
- `jlcpcb_cpl.csv`
- top and bottom preview images

The exporter omits test points, requires an LCSC number for every assembled
part, and verifies that BOM and CPL designators match. Review the previews and
run JLCPCB's online DFM analysis before ordering.

Some JLCPCB/EasyEDA parts use placement origins or orientations that differ from
the corresponding KiCad footprints. Vendor-specific translation and rotation
corrections for those parts are documented in `jlcpcb-placement-offsets.toml`.
They change only the exported CPL; they do not move PCB footprints or alter the
Gerbers. The exporter looks up each correction by LCSC part number, verifies the
KiCad footprint named in the configuration, rotates local position offsets with
the component, and warns if the expected reference designators have changed.
