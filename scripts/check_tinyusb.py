"""Check that a firmware retains USB MSC/CDC without unused TinyUSB RAM.

Ported from CrossPoint Reader #3488 (Sung-jin Brian Hong).
"""

import argparse
import re
import subprocess


def symbol_name(name):
    """The C name of a symbol GCC may have renamed: a static promoted by link-time optimisation becomes
    name.lto_priv.0 (RISC-V) or name$lto_priv$0 (Xtensa), and a clone name.constprop.0, name.isra.0 or name.part.0.
    No C name holds a '.' or a '$'."""
    return re.split(r"[.$]", name, maxsplit=1)[0]


def check_symbols(symbols):
    names = {symbol_name(line.split()[-1]) for line in symbols.splitlines() if line.split()}
    # The class drivers' entry points: the driver table takes their address, so they stay in the image as symbols
    # whatever gets inlined. A function such as tud_msc_set_sense does not: link-time optimisation inlines it into
    # its callers (docs/design/lto.md).
    required = {"mscd_init", "cdcd_init", "_mscd_itf"}
    forbidden = {
        "_audiod_fct", "ep_in_sw_buf", "ep_out_sw_buf", "_hidh_itf",
        "_midi_host", "_usbh_devices", "_dfu_ctx", "_netd_itf",
        "audiod_init", "hidh_init", "midih_init", "tuh_init", "tuh_rhport_init",
        "dfu_moded_init", "netd_init", "vendord_init", "videod_init", "hidd_init", "midid_init",
    }
    missing = required - names
    retained = forbidden & names
    if missing or retained:
        raise ValueError(f"TinyUSB link check: missing {sorted(missing)}, unwanted {sorted(retained)}")


def check_firmware(nm, firmware):
    result = subprocess.run([str(nm), "--defined-only", str(firmware)], check=True, capture_output=True, text=True)
    check_symbols(result.stdout)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware")
    parser.add_argument("--nm", required=True)
    args = parser.parse_args()
    check_firmware(args.nm, args.firmware)
    print("TinyUSB link check passed (MSC/CDC only).")
