#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Clean-room EDIF post-processor for Yosys Xilinx EDIF -> ISE 14.7 ngdbuild.

1. Vectorizes 1-bit scalar parity ports (DIP/DOP/DIPA/DOPA/DIPB/DOPB) on
   RAMB16_* cells to <0:0> array notation expected by ISE UNISIM models.
2. Normalizes top-level port net references when Yosys renames nets wired
   directly to top-level pads (e.g. IOBUF inout pads).
"""

import re
import sys

PARITY_NAMES = ("DIP", "DOP", "DIPA", "DOPA", "DIPB", "DOPB")


def match_paren(src: str, open_idx: int) -> int:
    depth = 0
    in_str = False
    for idx in range(open_idx, len(src)):
        ch = src[idx]
        if ch == '"':
            in_str = not in_str
        elif not in_str:
            if ch == "(":
                depth += 1
            elif ch == ")":
                depth -= 1
                if depth == 0:
                    return idx
    raise ValueError(f"Unmatched '(' at offset {open_idx}")


def fix_ramb16_parity(edif: str) -> tuple[str, int]:
    """Convert scalar parity ports on RAMB16_* cells and their portRefs to <0:0>."""
    fixed_cells: dict[str, set[str]] = {}
    out = []
    pos = 0
    cell_re = re.compile(r"\(cell\s+(RAMB16_[A-Za-z0-9_]+)\b")
    port_re = re.compile(
        r"\(port\s+(" + "|".join(PARITY_NAMES) + r")\s+\(direction\s+(INPUT|OUTPUT)\)\)"
    )

    for m in cell_re.finditer(edif):
        cname = m.group(1)
        start = m.start()
        end = match_paren(edif, start)
        block = edif[start : end + 1]
        ports = set()

        def repl_port(pm: re.Match[str]) -> str:
            pname, direction = pm.group(1), pm.group(2)
            ports.add(pname)
            return f'(port (array (rename {pname} "{pname}<0:0>") 1) (direction {direction}))'

        new_block = port_re.sub(repl_port, block)
        if ports:
            fixed_cells[cname] = ports
            out.append(edif[pos:start])
            out.append(new_block)
            pos = end + 1

    out.append(edif[pos:])
    edif = "".join(out)
    if not fixed_cells:
        return edif, 0

    # Collect instance names referencing fixed RAMB16 cells
    inst_map: dict[str, set[str]] = {}
    inst_re = re.compile(
        r"\(instance\s+(?:\(rename\s+([^\s()]+)\s+\"[^\"]*\"\)|([^\s()]+))\s+"
        r"\(viewRef\s+\S+\s+\(cellRef\s+(RAMB16_[A-Za-z0-9_]+)\s+\(libraryRef\s+LIB\)\)"
    )
    for m in inst_re.finditer(edif):
        iname = m.group(1) or m.group(2)
        cname = m.group(3)
        if cname in fixed_cells:
            inst_map[iname] = fixed_cells[cname]

    changes = 0
    ref_re = re.compile(
        r"\(portRef\s+(" + "|".join(PARITY_NAMES) + r")\s+\(instanceRef\s+([^\s()]+)\)\)"
    )

    def repl_ref(m: re.Match[str]) -> str:
        nonlocal changes
        pname, iname = m.group(1), m.group(2)
        if iname in inst_map and pname in inst_map[iname]:
            changes += 1
            return f"(portRef (member {pname} 0) (instanceRef {iname}))"
        return m.group(0)

    edif = ref_re.sub(repl_ref, edif)
    return edif, changes


def fix_top_port_nets(edif: str) -> tuple[str, int]:
    """Ensure renamed nets directly attached to top-level scalar or vector ports keep the port name."""
    array_port_re = re.compile(
        r'\(port\s+\(array\s+\(rename\s+([^\s()]+)\s+"[^\"]*?<(\d+):(\d+)>"\)\s+(\d+)\)\s+\(direction\s+(?:INPUT|OUTPUT|INOUT)\)\)'
    )
    array_ports: dict[str, tuple[int, int]] = {}
    for am in array_port_re.finditer(edif):
        array_ports[am.group(1)] = (int(am.group(2)), int(am.group(3)))

    net_re = re.compile(r"\(net\s+\(rename\s+([^\s()]+)\s+\"([^\"]*)\"\)\s+\(joined\b")
    scalar_port_re = re.compile(r"\(portRef\s+([^\s()]+)\)(?!\s*\(instanceRef)")
    member_port_re = re.compile(r"\(portRef\s+\(member\s+([^\s()]+)\s+(\d+)\)\)(?!\s*\(instanceRef)")
    out = []
    pos = 0
    changes = 0
    for m in net_re.finditer(edif):
        start = m.start()
        end = match_paren(edif, start)
        block = edif[start : end + 1]
        net_id, net_name = m.group(1), m.group(2)
        if net_name.startswith("u_"):
            pm = scalar_port_re.search(block)
            mm = member_port_re.search(block)
            target_name = None
            if pm and pm.group(1) != net_name:
                target_name = pm.group(1)
            elif mm and mm.group(1) in array_ports:
                pname = mm.group(1)
                idx = int(mm.group(2))
                hi, lo = array_ports[pname]
                bit = (hi - idx) if hi >= lo else (lo + idx)
                target_name = f"{pname}<{bit}>"
            if target_name and target_name != net_name:
                new_hdr = f'(net (rename {net_id} "{target_name}") (joined'
                old_hdr = f'(net (rename {net_id} "{net_name}") (joined'
                block = block.replace(old_hdr, new_hdr, 1)
                changes += 1
        out.append(edif[pos:start])
        out.append(block)
        pos = end + 1
    out.append(edif[pos:])
    return "".join(out), changes


def apply_iob_false(edif: str) -> tuple[str, int]:
    """Attach (property IOB (string \"FALSE\")) to ISP1760 usb_d/ext_rdata FFs."""
    net_pat = re.compile(
        r'\(net\s+\(rename\s+[^\s()]+\s+"[^"]*u_isp1760\.(?:usb_d_o\[\d+\]|usb_d_oe|ext_rdata\[\d+\])"\)\s+\(joined\b'
    )
    q_ref_re = re.compile(r"\(portRef\s+Q\s+\(instanceRef\s+([^\s()]+)\)\)")
    target_insts: set[str] = set()
    for m in net_pat.finditer(edif):
        block = edif[m.start() : match_paren(edif, m.start()) + 1]
        for qm in q_ref_re.finditer(block):
            target_insts.add(qm.group(1))
    if not target_insts:
        return edif, 0

    changes = 0
    inst_re = re.compile(r"\(instance\s+\(rename\s+([^\s()]+)\s+\"[^\"]*\"\)")
    out = []
    pos = 0
    for m in inst_re.finditer(edif):
        iname = m.group(1)
        if iname not in target_insts:
            continue
        start = m.start()
        end = match_paren(edif, start)
        block = edif[start : end + 1]
        if "(property IOB " not in block:
            block = block[:-1] + ' (property IOB (string "FALSE")))'
            changes += 1
        out.append(edif[pos:start])
        out.append(block)
        pos = end + 1
    out.append(edif[pos:])
    return "".join(out), changes


def main() -> int:
    if len(sys.argv) != 2:
        print(f"Usage: {sys.argv[0]} <file.edif>", file=sys.stderr)
        return 1
    path = sys.argv[1]
    with open(path, "r", encoding="ascii") as f:
        data = f.read()
    data, n_par = fix_ramb16_parity(data)
    data, n_net = fix_top_port_nets(data)
    data, n_iob = apply_iob_false(data)
    with open(path, "w", encoding="ascii") as f:
        f.write(data)
    print(f"fix_edif_ise: {path} (parity_refs={n_par}, top_nets={n_net}, iob_false={n_iob})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
