"""Set the crystal frequency every PHY in a .radioconf is calculated for.

The SDK's radioconfs assume the reference boards' 38.4 MHz crystal. Z-Wave
modules and SoCs (ZGM130S, EFR32ZG14) run from 39 MHz, and a PHY calculated
for the wrong crystal lands about 1.5 % off frequency. This adds (or
replaces) the xtal_frequency_hz profile input override in every
channel_config_entry, the same override the Radio Configurator writes.

Mbus-profile channel groups are skipped on Series 1: that profile does not
accept the input (it forces 38.4 MHz), so build-in-container.sh patches the
profile itself instead. The Series 2 Mbus profile requires both the crystal
and the preamble length as inputs. With --series2 they are added to every
Mbus group that lists its inputs; a group that names one of the SDK's
built-in PHYs already has them. The preamble is the 30 chips that Series 1
forces for mode S, which the TX timing relies on (wmbus_tx.c).

Usage: radioconf_xtal.py FILE.radioconf HZ [--series2]

AI-assisted: written with Claude Code.
"""
import sys
import xml.etree.ElementTree as ET


def set_xtal(path: str, hz: int) -> int:
    tree = ET.parse(path)
    n = 0
    entries = [
        e
        for base in tree.getroot().iter("base_channel_configuration")
        if base.get("profile") != "Mbus"
        for e in base.iter("channel_config_entry")
    ]
    for entry in entries:
        overrides = entry.find("profile_input_overrides")
        if overrides is None:
            overrides = ET.SubElement(entry, "profile_input_overrides")
        for ov in list(overrides.findall("override")):
            if ov.findtext("key") == "xtal_frequency_hz":
                overrides.remove(ov)
        ov = ET.SubElement(overrides, "override")
        ET.SubElement(ov, "key").text = "xtal_frequency_hz"
        ET.SubElement(ov, "value").text = str(hz)
        n += 1
    ET.indent(tree, space="  ")
    tree.write(path, encoding="UTF-8", xml_declaration=True)
    return n


def add_mbus_inputs(path: str, hz: int) -> int:
    tree = ET.parse(path)
    n = 0
    for base in tree.getroot().iter("base_channel_configuration"):
        inputs = base.find("profile_inputs")
        if base.get("profile") != "Mbus" or inputs is None:
            continue
        have = {i.findtext("key") for i in inputs}
        for key, value in (("xtal_frequency_hz", hz), ("preamble_length", 30)):
            if key not in have:
                i = ET.SubElement(inputs, "input")
                ET.SubElement(i, "key").text = key
                ET.SubElement(i, "value").text = str(value)
        n += 1
    ET.indent(tree, space="  ")
    tree.write(path, encoding="UTF-8", xml_declaration=True)
    return n


if __name__ == "__main__":
    path, hz = sys.argv[1], int(sys.argv[2])
    if sys.argv[3:] == ["--series2"]:
        print(f"{path}: Series 2 inputs set in {add_mbus_inputs(path, hz)} Mbus channel group(s)")
    n = set_xtal(path, hz)
    print(f"{path}: xtal_frequency_hz={hz} set in {n} non-Mbus channel group(s)")
