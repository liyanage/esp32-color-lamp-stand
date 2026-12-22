# Repository guidance for agents

## PCB sources

The authoritative hardware sources are the KiCad files in `pcb/`, including
the project-local symbol library and `sym-lib-table`. Gerbers, BOMs, CPLs, and
preview images are generated artifacts; do not edit them manually.

Preserve these intentional design choices unless the user explicitly requests
a redesign:

- The ESP32-S3 module antenna projects over the large interior PCB cutout.
- The board uses two copper layers with GND zones on both sides.
- Test points are present on the PCB but excluded from assembly.

Do not recreate or restore the retired redesign/migration scripts. They used
hard-coded placements and could overwrite the finished schematic or layout.

## Independent pin audit

Before specifying a pinout or creating a symbol, look up the manufacturer's
datasheet for the exact part number and package. Cross-check the pin table
against the package drawing, including pin 1 and the viewing direction. Cite
the page or figure. If you cannot verify a pin, flag it and stop short of
recommending a connection.

Before manufacturing, independently audit every IC, module, connector and
addressable LED. A wrong symbol can pass both ERC and DRC, as U5 did on
`pcb-v2.0.0`.

1. Confirm the LCSC selection, manufacturer, part number and package. Derive
   each physical pin's function from the datasheet and its expected net from
   the circuit's intended operation. Treat existing symbols, previous
   advice and `pcb/pinout.toml` as claims to check. Never generate expectations
   from the design being tested or change them just to make a check pass.
2. Run `make -C pcb check` and review `pcb/manufacturing/reports/pinout.md`.
   Compare pin number, manufacturer function, schematic function and net,
   PCB pad net, expected net and pass/fail. Check custom library symbols against
   their schematic copies and verify pad numbering on the actual footprint.
   Pay special attention to repeated supply pins, exposed pads and unused pins.
3. Share the comparison and sources. List any discrepancies or unverified
   items and withhold manufacturing sign-off until they are resolved. Update
   the expectations and their citations alongside intentional design changes.

## PCB workflow

Run these commands from the repository root:

```sh
make -C pcb check
make -C pcb manufacturing
```

`check` runs the pin audit, error-level ERC and DRC, unconnected item checks
and schematic/PCB parity. `manufacturing` repeats those checks before generating
the JLCPCB Gerber ZIP, BOM, CPL, and preview images.

Run the checks after changing the schematic or PCB. Regenerate manufacturing
files only after the design is saved and routing and zones are final. Review
KiCad warnings and the generated previews before release.

The exporter requires an LCSC field on every assembled schematic component and
requires BOM and CPL designators to match. Keep JLCPCB part selections in the
schematic fields so the generated BOM remains reproducible.

## Git and external actions

- Use `--no-gpg-sign` when creating commits.
- Do not place, submit, or pay for a manufacturing order without explicit user
  confirmation.
- Uploading files for analysis is not authorization to place an order.
