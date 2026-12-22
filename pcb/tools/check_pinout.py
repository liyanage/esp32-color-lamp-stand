"""Compare independent pin expectations with KiCad's schematic and copper exports."""

from collections import defaultdict
from pathlib import Path
import re
import tomllib
from xml.etree import ElementTree as ET


class Connections:
    def __init__(self):
        self.pins: dict[str, dict[str, set[str]]] = defaultdict(lambda: defaultdict(set))
        self.members: dict[str, set[str]] = defaultdict(set)

    def add(self, ref: str, pin: str, net: str) -> None:
        # A single electrical pin can have several copper lands, e.g. U1.41.
        self.pins[ref][pin].add(net)
        self.members[net].add(f"{ref}.{pin}")

    def matches(self, ref: str, pin: str, expected: str) -> bool:
        nets = self.pins[ref].get(pin, set())
        if len(nets) != 1:
            return False
        net = next(iter(nets))
        endpoint = f"{ref}.{pin}"
        if expected == "NC":
            return net.startswith("unconnected-(") and self.members[net] == {endpoint}
        if expected.startswith("@"):
            return bool(net) and self.members[net] == {endpoint, expected[1:]}
        return net == expected

    def describe(self, ref: str, pin: str) -> str:
        nets = self.pins[ref].get(pin, set())
        return ", ".join(net or "no net" for net in sorted(nets)) or "missing"


def read_board(root: ET.Element) -> Connections:
    copper = {
        layer.attrib["name"]
        for layer in root.findall(".//{*}Layer")
        if layer.get("layerFunction") == "CONDUCTOR"
    }
    board = Connections()
    # IPC-2581 also lists the same pads on mask and paste layers without nets.
    for layer in root.findall(".//{*}LayerFeature"):
        if layer.get("layerRef") not in copper:
            continue
        for group in layer.findall("{*}Set"):
            for pad in group.findall("{*}Pad/{*}PinRef"):
                board.add(pad.attrib["componentRef"], pad.attrib["pin"], group.get("net", ""))
    return board


def read_schematic(root: ET.Element) -> tuple[Connections, dict[tuple[str, str], str]]:
    schematic = Connections()
    functions = {}
    for net in root.findall("./nets/net"):
        for node in net.findall("node"):
            ref, pin = node.attrib["ref"], node.attrib["pin"]
            schematic.add(ref, pin, net.attrib["name"])
            # KiCad disambiguates repeated names such as VIN with a pin suffix.
            functions[ref, pin] = node.get("pinfunction", "").removesuffix(f"_{pin}")
    return schematic, functions


def load_expectations(path: Path) -> dict:
    with path.open("rb") as source:
        parts = tomllib.load(source)
    if not parts:
        raise ValueError("no pin expectations")
    for ref, part in parts.items():
        if not isinstance(part, dict) or not isinstance(part.get("pins"), dict) or not part["pins"]:
            raise ValueError(f"{ref} missing pins")
        for key in ("part", "lcsc", "footprint", "source"):
            if not isinstance(part.get(key), str) or not part[key]:
                raise ValueError(f"{ref} missing {key}")
        for pin, spec in part["pins"].items():
            if (
                not isinstance(spec, list)
                or len(spec) not in (2, 3)
                or not all(isinstance(value, str) for value in spec)
                or not spec[0]
                or not spec[1]
            ):
                raise ValueError(f"invalid pin expectation for {ref}.{pin}")

    chain = parts.pop("led_chain", None)
    if chain:
        count = chain["count"]
        if not isinstance(count, int) or count < 1 or not chain["input_net"]:
            raise ValueError("invalid LED chain length or input")
        for i in range(1, count + 1):
            if f"D{i}" in parts:
                raise ValueError(f"D{i} already covered by led_chain")
            pins = {}
            for pin, (function, net, *alias) in chain["pins"].items():
                if net.startswith("previous."):
                    net = f"@D{i - 1}.{net.split('.')[1]}" if i > 1 else chain["input_net"]
                elif net.startswith("next."):
                    net = f"@D{i + 1}.{net.split('.')[1]}" if i < count else "NC"
                pins[pin] = [function, net, *alias]
            parts[f"D{i}"] = {**chain, "pins": pins}
    return parts


def check_parts(parts: dict, schematic: ET.Element, board: ET.Element) -> list[str]:
    errors = []
    components = {c.attrib["ref"]: c for c in schematic.findall("./components/comp")}
    packages = {}
    for item in board.findall(".//{*}BomItem"):
        fields = {
            c.attrib["textualCharacteristicName"]: c.get("textualCharacteristicValue")
            for c in item.findall("{*}Characteristics/{*}Textual")
        }
        for component in item.findall("{*}RefDes"):
            packages[component.attrib["name"]] = (component.get("packageRef"), fields)
    for ref in sorted((components.keys() | packages.keys()) - parts.keys()):
        if re.fullmatch(r"[UJD]\d+", ref):
            errors.append(f"{ref} has no reviewed pin assignments")
    for ref, part in parts.items():
        if ref not in components:
            errors.append(f"{ref} missing from schematic")
            continue
        component = components[ref]
        package, fields = packages.get(ref, (None, {}))
        checks = {
            "value": (component.findtext("value"), part["part"]),
            "manufacturer part": (
                component.findtext('fields/field[@name="Manufacturer Part Number"]'),
                part["part"],
            ),
            "LCSC": (component.findtext('fields/field[@name="LCSC"]'), part["lcsc"]),
            "footprint": (component.findtext("footprint"), part["footprint"]),
            "PCB package": (package, part["footprint"].split(":")[-1]),
            "PCB manufacturer part": (fields.get("Manufacturer Part Number"), part["part"]),
            "PCB LCSC": (fields.get("LCSC"), part["lcsc"]),
        }
        for field, (actual, expected) in checks.items():
            if actual != expected:
                errors.append(f"{ref} {field} expected {expected}, found {actual}")
    return errors


def check_pinout(config: Path, schematic_xml: Path, board_xml: Path, report: Path) -> None:
    try:
        parts = load_expectations(config)
        schematic_root = ET.parse(schematic_xml).getroot()
        board_root = ET.parse(board_xml).getroot()
        schematic, functions = read_schematic(schematic_root)
        board = read_board(board_root)
        errors = check_parts(parts, schematic_root, board_root)
    except (KeyError, ValueError, TypeError, OSError, ET.ParseError) as exc:
        raise RuntimeError(f"Cannot verify pin assignments using {config}: {exc}") from exc

    lines = [
        "NC means an isolated unused pin. `@` marks the sole other pin on an LED link.",
        "The functions and expected nets come from the reviewed `pinout.toml` file.",
        "",
    ]
    count = 0
    for ref, part in parts.items():
        lines.extend(
            [
                f"## {ref} · [{part['part']}]({part['source']}) · {part['lcsc']}",
                "",
                "| Pin | Datasheet | Symbol | Expected net | Schematic net | PCB net | Result |",
                "| --- | --- | --- | --- | --- | --- | --- |",
            ]
        )
        extra = (board.pins[ref].keys() | schematic.pins[ref].keys()) - part["pins"].keys()
        for pin in sorted(extra):
            errors.append(f"{ref}.{pin} has no reviewed pin assignment")
        for pin, (function, net, *alias) in part["pins"].items():
            count += 1
            name = functions.get((ref, pin))
            ok = (
                name in (function, *alias)
                and schematic.pins[ref].get(pin) == board.pins[ref].get(pin)
                and schematic.matches(ref, pin, net)
                and board.matches(ref, pin, net)
            )
            symbol = "missing" if name is None else name or "unnamed"
            sch_text = schematic.describe(ref, pin)
            pcb_text = board.describe(ref, pin)
            if not ok:
                errors.append(
                    f"{ref}.{pin} expected {function} on {net}, "
                    f"found symbol {symbol} on {sch_text}, PCB {pcb_text}"
                )
            lines.append(
                f"| {pin} | {function} | {symbol} | `{net}` | `{sch_text}` | `{pcb_text}` | "
                f"{'PASS' if ok else '**FAIL**'} |"
            )
        lines.append("")

    status = f"{count} pins on {len(parts)} components"
    result = "**FAILED**" if errors else "**Passed**"
    summary = ["# Pin-to-net verification", "", f"{result} · {status}", ""]
    if errors:
        summary.extend(f"- {error}" for error in errors)
        summary.append("")
    report.write_text("\n".join(summary + lines), encoding="utf-8")
    if errors:
        raise RuntimeError(f"Pin verification failed ({report})\n" + "\n".join(errors))
    print(f"Verified {status} ({report})")
