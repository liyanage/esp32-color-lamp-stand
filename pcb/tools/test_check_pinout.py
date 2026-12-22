"""Exercise the pin audit using temporary copies of real KiCad exports."""

from pathlib import Path
import tempfile
import unittest
from xml.etree import ElementTree as ET

from check_pinout import check_pinout
from export_manufacturing import PINOUT, export_pinout_inputs, find_kicad_cli


class PinoutTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        directory = tempfile.TemporaryDirectory()
        cls.addClassCleanup(directory.cleanup)
        cls.path = Path(directory.name)
        cls.sch_file, cls.pcb_file = export_pinout_inputs(find_kicad_cli(), cls.path)

    def setUp(self):
        self.sch = ET.parse(self.sch_file)
        self.pcb = ET.parse(self.pcb_file)
        self.report = self.path / "pinout.md"

    def audit(self):
        sch, pcb = self.path / "test-sch.xml", self.path / "test-pcb.xml"
        self.sch.write(sch)
        self.pcb.write(pcb)
        check_pinout(PINOUT, sch, pcb, self.report)

    def move_u5_pin(self, number, function, net):
        nets = self.sch.findall("./nets/net")
        groups = self.pcb.findall(".//{*}LayerFeature[@layerRef='F.Cu']/{*}Set")
        for n in nets:
            node = n.find(f"node[@ref='U5'][@pin='{number}']")
            if node is not None:
                n.remove(node)
                node.set("pinfunction", f"{function}_{number}")
                next(dst for dst in nets if dst.get("name") == net).append(node)
                break
        for group in groups:
            pad = group.find(f"{{*}}Pad/{{*}}PinRef[@componentRef='U5'][@pin='{number}']/..")
            if pad is not None:
                group.remove(pad)
                next(dst for dst in groups if dst.get("net") == net).append(pad)
                break

    def test_current_design(self):
        self.audit()
        self.assertIn("**Passed**", self.report.read_text())

    def test_matching_but_incorrect_v2_pinout(self):
        for pin, name, net in [
            (1, "CT", "/TPS_CT"),
            (2, "GND", "GND"),
            (4, "VIN", "/+5V"),
            (5, "VBIAS", "/+5V"),
            (6, "VIN", "/+5V"),
        ]:
            self.move_u5_pin(pin, name, net)
        with self.assertRaises(RuntimeError) as failure:
            self.audit()
        message = str(failure.exception)
        for pin in (1, 2, 4, 5, 6):
            self.assertIn(f"U5.{pin} expected", message)
        self.assertIn("U5.4 expected VBIAS on /+5V, found symbol VIN on /+5V", message)
        self.assertEqual(self.report.read_text().count("**FAIL**"), 5)

    def test_missing_thermal_pad(self):
        pad = self.pcb.find(
            ".//{*}LayerFeature[@layerRef='F.Cu']/{*}Set/{*}Pad/"
            "{*}PinRef[@componentRef='U5'][@pin='9']"
        )
        pad.set("pin", "99")
        with self.assertRaisesRegex(RuntimeError, r"U5\.9 expected EP on GND.*PCB missing"):
            self.audit()

    def test_unexpected_connection_to_unused_pin(self):
        pin = self.sch.find("./nets/net/node[@ref='U3'][@pin='4']/..")
        ET.SubElement(pin, "node", ref="R99", pin="1")
        with self.assertRaisesRegex(RuntimeError, r"U3\.4 expected NC"):
            self.audit()

    def test_one_land_of_repeated_pad_on_wrong_net(self):
        pad = self.pcb.find(".//{*}LayerFeature[@layerRef='F.Cu']/{*}Set[@net='/+5V']")
        ET.SubElement(ET.SubElement(pad, "Pad"), "PinRef", componentRef="U1", pin="41")
        with self.assertRaisesRegex(RuntimeError, r"U1\.41 expected EPAD on GND"):
            self.audit()

    def test_extra_endpoint_on_led_link(self):
        link = self.sch.find("./nets/net/node[@ref='D9'][@pin='2']/..")
        ET.SubElement(link, "node", ref="R99", pin="1")
        with self.assertRaisesRegex(RuntimeError, r"D9\.2 expected DO on @D10\.4"):
            self.audit()

    def test_unreviewed_part(self):
        ET.SubElement(self.sch.find("./components"), "comp", ref="U6")
        with self.assertRaisesRegex(RuntimeError, "U6 has no reviewed pin assignments"):
            self.audit()

    def test_changed_ordering_code(self):
        self.sch.find('./components/comp[@ref="U5"]/fields/field[@name="LCSC"]').text = "C123"
        with self.assertRaisesRegex(RuntimeError, "U5 LCSC expected C524777, found C123"):
            self.audit()
