#!/usr/bin/env python3
"""Check that knxprod/nuki_hub_knx_ets.xml matches the firmware constants
in src/KnxBridge.cpp (manufacturer, application number/version, mask,
group objects 1..8, 5-byte parameter block). Exits non-zero on drift.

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
    check(cpp_const(cpp, "KNX_ETS_DEVICE_VERSION") == 2,
          "KNX_ETS_DEVICE_VERSION must be 2 (parameter block layout v2)")

    param_offsets = {
        "KNX_ETS_PARAM_SEND_ON_INIT": 0,
        "KNX_ETS_PARAM_ACTION_POLARITY": 1,
        "KNX_ETS_PARAM_ALLOW_UNLOCK": 2,
        "KNX_ETS_PARAM_ALLOW_UNLATCH": 2,
        "KNX_ETS_PARAM_ALLOW_LOCKNGO": 2,
        "KNX_ETS_PARAM_IGNORE_REPEATS": 3,
        "KNX_ETS_PARAM_STATUS_STARTUP_DELAY": 4,
    }
    for name, offset in param_offsets.items():
        check(cpp_const(cpp, name) == offset, f"{name} must be parameter byte {offset}")

    segment = one(root, ".//k:RelativeSegment")
    check(segment.get("Size") == "5" and segment.get("Offset") == "0",
          "parameter RelativeSegment must be Offset 0, Size 5")
    for proc in findall(root, ".//k:LoadProcedure"):
        for ctrl in findall(proc, ".//k:LdCtrlRelSegment"):
            check(ctrl.get("Size") == "5", "LdCtrlRelSegment must be Size 5")
        for ctrl in findall(proc, ".//k:LdCtrlWriteRelMem"):
            check(ctrl.get("Size") == "5" and ctrl.get("Offset") == "0",
                  "LdCtrlWriteRelMem must be Offset 0, Size 5")

    params = {p.get("Name"): p for p in findall(root, ".//k:Parameter")}
    expected_params = {
        "SendStatusOnInit": ("PT-sendOnInit", 0, "0", "1"),
        "ActionPolarity": ("PT-actionPolarity", 1, "0", "0"),
        "AllowUnlock": ("PT-commandAllow", 2, "0", "1"),
        "AllowUnlatch": ("PT-commandAllow", 2, "1", "1"),
        "AllowLockNgo": ("PT-commandAllow", 2, "2", "1"),
        "IgnoreRepeatedCommands": ("PT-ignoreRepeats", 3, "0", "0"),
        "StatusStartupDelay": ("PT-statusDelay", 4, "0", "0"),
    }
    check(sorted(params) == sorted(expected_params),
          f"parameters must be {sorted(expected_params)}, got {sorted(params)}")
    for name, (ptype, offset, bit_offset, default) in expected_params.items():
        p = params.get(name)
        if p is None:
            continue
        check(p.get("ParameterType") == f"M-00FA_A-4E48-01-0000_{ptype}",
              f"{name}: wrong ParameterType {p.get('ParameterType')!r}")
        check(p.get("Value") == default, f"{name}: Value={p.get('Value')!r}, expected {default!r}")
        mem = one(p, "k:Memory")
        check(mem.get("CodeSegment") == "M-00FA_A-4E48-01-0000_RS-04-00000" and
              mem.get("Offset") == str(offset) and mem.get("BitOffset") == bit_offset,
              f"{name}: Memory must be Offset {offset}, BitOffset {bit_offset}")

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
    check(len(findall(root, ".//k:ParameterRefRef")) == 7, "ParameterBlock must reference 7 Parameters")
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
