#!/usr/bin/env python3
"""Check that knxprod/nuki_hub_knx_ets.xml matches the firmware constants
in src/KnxBridge.cpp (manufacturer, application number/version, mask,
group objects 1..8, parameter block size/offset). Exits non-zero on drift.

Usage: python3 knxprod/check_knxprod.py [path-to-xml] [path-to-KnxBridge.cpp]
"""
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

NS = {"k": "http://knx.org/xml/project/11"}


def findall(root, path):
    return root.findall(path, NS)


def one(root, path):
    hits = findall(root, path)
    if len(hits) != 1:
        raise AssertionError(f"expected exactly 1 match for {path}, got {len(hits)}")
    return hits[0]


def cpp_const(text, name):
    m = re.search(rf"{name}\s*=\s*(0x[0-9A-Fa-f]+|\d+)", text)
    if not m:
        raise AssertionError(f"constant {name} not found in KnxBridge.cpp")
    return int(m.group(1), 0)


def main():
    here = Path(__file__).resolve().parent
    xml_path = Path(sys.argv[1]) if len(sys.argv) > 1 else here / "nuki_hub_knx_ets.xml"
    cpp_path = Path(sys.argv[2]) if len(sys.argv) > 2 else here.parent / "src" / "KnxBridge.cpp"

    root = ET.parse(xml_path).getroot()
    cpp = cpp_path.read_text(errors="ignore")
    errors = []

    def check(cond, msg):
        if not cond:
            errors.append(msg)

    manufacturer = one(root, ".//k:Manufacturer")
    check(manufacturer.get("RefId") == f"M-{cpp_const(cpp, 'KNX_ETS_MANUFACTURER_ID'):04X}",
          f"Manufacturer RefId {manufacturer.get('RefId')} does not match KNX_ETS_MANUFACTURER_ID")

    app = one(root, ".//k:ApplicationProgram")
    check(int(app.get("ApplicationNumber")) == cpp_const(cpp, "KNX_ETS_APPLICATION_NUMBER"),
          "ApplicationNumber does not match KNX_ETS_APPLICATION_NUMBER")
    check(int(app.get("ApplicationVersion")) == cpp_const(cpp, "KNX_ETS_APPLICATION_VERSION"),
          "ApplicationVersion does not match KNX_ETS_APPLICATION_VERSION")
    check(app.get("MaskVersion") == "MV-07B0", "MaskVersion must be MV-07B0 (Bau07B0/TP1)")
    check(cpp_const(cpp, "KNX_ETS_PARAM_SEND_ON_INIT") == 0,
          "KNX_ETS_PARAM_SEND_ON_INIT must be parameter byte 0")

    segment = one(root, ".//k:RelativeSegment")
    check(segment.get("Size") == "1" and segment.get("Offset") == "0",
          "parameter RelativeSegment must be Offset 0, Size 1")
    param = one(root, ".//k:Parameter")
    mem = one(param, "k:Memory")
    check(mem.get("Offset") == "0" and mem.get("BitOffset") == "0",
          "parameter must be at Offset 0, BitOffset 0")
    check(param.get("Value") == "1", "SendStatusOnInit default must be 1 (Enabled)")

    objects = {int(o.get("Number")): o for o in findall(root, ".//k:ComObject")}
    check(sorted(objects) == list(range(1, 9)), f"group objects must be 1..8, got {sorted(objects)}")
    expected = {
        1: ("1 Bit", "Enabled", "Enabled", "Enabled", "Disabled", "Enabled", "DPST-1-1"),
        2: ("1 Bit", "Disabled", "Enabled", "Enabled", "Disabled", "Disabled", "DPST-1-1"),
        3: ("1 Bit", "Disabled", "Enabled", "Enabled", "Disabled", "Disabled", "DPST-1-1"),
        4: ("1 Bit", "Disabled", "Enabled", "Enabled", "Disabled", "Disabled", "DPST-1-1"),
        5: ("1 Byte", "Enabled", "Disabled", "Enabled", "Enabled", "Disabled", ""),
        6: ("1 Bit", "Enabled", "Disabled", "Enabled", "Enabled", "Disabled", "DPST-1-1"),
        7: ("1 Bit", "Enabled", "Disabled", "Enabled", "Enabled", "Disabled", "DPST-1-1"),
        8: ("1 Byte", "Enabled", "Disabled", "Enabled", "Enabled", "Disabled", "DPST-5-1"),
    }
    flag_names = ("ObjectSize", "ReadFlag", "WriteFlag", "CommunicationFlag", "TransmitFlag", "UpdateFlag", "DatapointType")
    for number, wants in expected.items():
        obj = objects.get(number)
        if obj is None:
            continue
        for flag, want in zip(flag_names, wants):
            check(obj.get(flag) == want,
                  f"group object {number}: {flag}={obj.get(flag)!r}, expected {want!r}")

    # Every ComObject/Parameter must be referenced from the parameter block.
    block_refs = {e.get("RefId") for e in findall(root, ".//k:ParameterBlock/*")}
    check(len(findall(root, ".//k:ComObjectRefRef")) == 8, "ParameterBlock must reference 8 ComObjects")
    check(len(findall(root, ".//k:ParameterRefRef")) == 1, "ParameterBlock must reference 1 Parameter")
    for ref in findall(root, ".//k:ComObjectRef") + findall(root, ".//k:ParameterRef"):
        check(ref.get("Id") in block_refs, f"{ref.get('Id')} is not referenced by the ParameterBlock")

    if errors:
        print("knxprod check FAILED:")
        for error in errors:
            print(f" - {error}")
        return 1
    print(f"knxprod check OK: {xml_path} matches KNX_ETS constants in {cpp_path}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
