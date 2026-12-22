# The TPS22975 board respin and how to prevent a repeat

## Why the mistake survived

You had already asked me to check the datasheets, reference designs, schematic
and PCB before manufacturing. I gave you an incorrect pin table for the
TPS22975DSGR load switch (U5), presented it as the exact DSG pinout and then
missed the error during review. You entered the assignments I supplied.
I can't trace that table to a verified source.

Here is the [original v2.0.0 design](https://github.com/liyanage/esp32-color-lamp-stand/tree/pcb-v2.0.0/pcb)
compared with [TI's package drawing and pin table, section 6, page 3](https://www.ti.com/lit/ds/symlink/tps22975.pdf#page=3).

| Pin | Original symbol | TI function | Original PCB net | Intended PCB net |
| --- | --- | --- | --- | --- |
| 1 | **CT** | VIN | TPS_CT | +5 V |
| 2 | **GND** | VIN | GND | +5 V |
| 3 | ON | ON | +3.3 V | +3.3 V |
| 4 | **VIN** | VBIAS | +5 V | +5 V |
| 5 | **VBIAS** | GND | +5 V | GND |
| 6 | **VIN** | CT | +5 V | TPS_CT |
| 7 | VOUT | VOUT | LED_5V | LED_5V |
| 8 | VOUT | VOUT | LED_5V | LED_5V |
| Exposed pad (pad 9 in KiCad) | EP | Thermal pad | GND | GND |

**Five pin functions were wrong, and four pads were on the wrong net.**
Pin 4 illustrates why both checks matter. VIN and VBIAS both use +5 V in
this design, so a net-only check would have missed the incorrect name.

The most damaging errors were on pins 2 and 5. The board grounded one of
the switch's two VIN pins and applied +5 V to its GND pin. The ESP32 could
run from its separate regulator, but the switched LED supply measured 0 V
at TP5. Removing U5 and bypassing it brought the LEDs back at the cost of
the controlled power-up ramp.

KiCad checked the circuit against the symbol we gave it. The schematic and
PCB agreed because they shared the same bad pin table. Our review needed
an independent comparison between TI's numbered pins and the nets assigned
to the physical pads. Checking pin 2 alone would have exposed the error.
The [respin](https://github.com/liyanage/esp32-color-lamp-stand/commit/b6f826111b3a11cab7ebec23ad797a3418f46df4)
corrected the symbol and rerouted the affected pads.

## What I would prompt differently

### 1. When creating a custom symbol

> Before giving me any pin assignments, retrieve the manufacturer's original
> datasheet for the exact orderable part number and package. Inspect both the
> pin configuration diagram and the pin function table. Cross-check them,
> including the location of pin 1 and whether the drawing shows the top or
> bottom view. Cite the page number and provide a link.
>
> Never infer pin assignments from memory or similar components. If you
> cannot access the datasheet or verify a pin, stop and tell me which
> assignment is uncertain.

### 2. During the final electrical review

This is the single most useful prompt I would add.

> Perform an independent pin-by-pin audit of every IC on this board.
>
> For each component, independently retrieve the manufacturer's datasheet
> and extract the physical pin assignments. Determine the expected connections
> from the circuit's intended operation. Then extract the actual numbered pad
> connections directly from the KiCad PCB file.
>
> Produce a comparison table containing physical pin number, manufacturer
> function, schematic function, schematic net, actual PCB net, expected net
> and pass/fail. Link each part to the page or figure you used.
>
> Treat the KiCad symbol definitions and all previous advice in this
> conversation as potentially incorrect. Pay particular attention to custom
> symbols, exposed thermal pads, duplicated supply pins and package variants.
>
> Explicitly identify anything you could not independently verify. Do not
> declare the board ready for manufacturing while discrepancies remain
> unexplained.

### 3. Before ordering, use a fresh agent session

> You are independently reviewing a PCB designed by another engineer with
> AI assistance. Assume there may be plausible-looking but incorrect
> component definitions. Your job is to find anything that could cause a
> manufactured board to malfunction. Independently establish the correctness
> of the design from primary manufacturer documentation.

A fresh session can reduce the chance that the reviewer accepts its own
earlier conclusions. Give it the design files and the intended behavior,
and ask for the same pin-by-pin comparison.

## My strongest recommendation

**Require evidence of verification.** A request to be thorough leaves room
for a reviewer to repeat a confident mistake. A table that puts “TI pin 2
is VIN” beside “PCB pad 2 is GND” makes the contradiction visible.

Put the independent audit in the project's [AGENTS.md](../AGENTS.md#independent-pin-audit)
and keep a small, separately reviewed [pin-to-net map](pinout.toml) under
version control. Derive it from manufacturer documentation and design intent.
Generating it from the schematic would reproduce the same mistake.

This project now runs that comparison with `make -C pcb check` and before
manufacturing export. The [PCB guide](README.md#pin-assignments) explains
how to read the report. The automated check guards against regressions.
Reviewers still need to verify the map itself and the physical footprint
against the package drawing.
