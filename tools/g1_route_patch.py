#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Clean-room XDL post-PAR route patcher and verifier for Pano Logic G1 (XC3S1600E-5FGG320C).

Steers left-edge LIOIS output nets and top BUFGMUX clock/select inputs onto
known-good PIP arcs on this G1 FPGA, bypasses stuck-HIGH IOIS_G3_B1 outputs
on eth_txd[0..1] via combinational OMUX::O2 / IOIS_G4_B1, and verifies all
critical routes before emitting the final NCD.
"""

import heapq
import os
import re
import subprocess
import sys
import tempfile


def run_cmd(cmd: list[str]) -> str:
    proc = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if proc.returncode != 0:
        sys.stderr.write(proc.stdout)
        raise SystemExit(f"Command failed ({proc.returncode}): {' '.join(cmd)}")
    return proc.stdout


def find_inst_name(text: str, suffixes: tuple[str, ...]) -> str | None:
    for sfx in suffixes:
        pat = re.compile(r'inst\s+"([^"]*' + re.escape(sfx) + r')"\s+')
        m = pat.search(text)
        if m:
            return m.group(1)
    return None


def has_inpin(text: str, inst_name: str, pin_name: str) -> bool:
    pat = re.compile(r'inpin\s+"' + re.escape(inst_name) + r'"\s+' + re.escape(pin_name) + r'\s*,')
    return bool(pat.search(text))


def find_net_block(text: str, inst_name: str, pin_name: str) -> tuple[int, int, str]:
    pat = re.compile(
        r'net\s+"[^"]+"\s*[^;]*?inpin\s+"' + re.escape(inst_name) + r'"\s+' + re.escape(pin_name) + r'\s*,[^;]*;',
        re.DOTALL,
    )
    m = pat.search(text)
    if not m:
        raise SystemExit(f'ERROR: net driving "{inst_name}".{pin_name} not found')
    return m.start(), m.end(), m.group(0)


def replace_net_pips(text: str, inst_name: str, pin_name: str, pips: list[str]) -> str:
    start, end, blk = find_net_block(text, inst_name, pin_name)
    idx = blk.find("  pip ")
    if idx < 0:
        idx = blk.rfind(";")
    body = "".join(f"  pip {p} , \n" for p in pips) + "  ;"
    return text[:start] + blk[:idx] + body + text[end:]


_PIP_RE = re.compile(r"pip\s+(\S+)\s+(\S+)\s*->\s*(\S+)\s*,")
_INT_RE = re.compile(r"^(?:CLB|BRAM\d_SMALL(?:_BRK)?)_X(\d+)Y(\d+)$")
_BEG_RE = re.compile(r"^(?:([WENS])2|([NS])6)BEG(\d+)$")
_DIR_XY = {"E": (1, 0), "W": (-1, 0), "N": (0, 1), "S": (0, -1)}
_SKIP_SRC = ("F", "G", "BX", "BY", "CE", "SR", "CLK", "CIN", "COUT", "BRAM_", "MULT_")


def _step_wire(x: int, y: int, w: str) -> tuple[tuple[int, int, str], ...]:
    if w.startswith("OMUX"):
        return ((x, y, w),)
    m = _BEG_RE.match(w)
    if not m:
        return ()
    if m.group(1) is not None:
        d, ln, idx, d1, d2 = m.group(1), "2", m.group(3), 1, 2
    else:
        d, ln, idx, d1, d2 = m.group(2), "6", m.group(3), 3, 6
    dx, dy = _DIR_XY[d]
    return ((x + d1 * dx, y + d1 * dy, f"{d}{ln}MID{idx}"), (x + d2 * dx, y + d2 * dy, f"{d}{ln}END{idx}"))


def build_clb_index(text: str) -> tuple[dict[tuple[int, int], str], dict[str, set[str]], set[tuple[str, str]]]:
    """Collect CLB/BRAM routing tile coordinates, observed legal arcs, and occupied (tile, dst) wires."""
    tiles: dict[tuple[int, int], str] = {}
    arcs: dict[str, set[str]] = {}
    used: set[tuple[str, str]] = set()
    for m in _PIP_RE.finditer(text):
        t, s, d = m.group(1), m.group(2), m.group(3)
        used.add((t, d))
        mi = _INT_RE.match(t)
        if not mi:
            continue
        xy = (int(mi.group(1)), int(mi.group(2)))
        if xy not in tiles or t.startswith("CLB_"):
            tiles[xy] = t
        if t.startswith("CLB_") and (
            (_BEG_RE.match(d) and not s.startswith(_SKIP_SRC))
            or (re.match(r"^[XY]Q?[0-3]$", s) and d.startswith("OMUX"))
        ):
            arcs.setdefault(s, set()).add(d)
    for x in (1, 2):
        for y in range(1, 77):
            tiles.setdefault((x, y), f"CLB_X{x}Y{y}")
    return tiles, arcs, used


_BAD_LIOIS_W6_RE = re.compile(
    r"pip\s+(?:(?:LIOIS_X0Y28|LIOIS_X0Y32|LIOIS_X0Y33|LIOIS_X0Y34|LIOIS_PCI_X0Y40|LIOIS_PCI_X0Y41)\s+W6(?:MID|END)\d+\s*->\s*\S+|LIOIS_BRK_X0Y54\s+W6(?:MID|END)\d+\s*->\s*E2BEG\d+)\s*,"
)


def splice_clb_wire(
    text: str,
    pad: str,
    pin: str,
    dst_x: int,
    dst_y: int,
    dst_wire: str,
    tile: str,
    old_dst: str,
    tail_pips: list[str],
    idx: tuple[dict[tuple[int, int], str], dict[str, set[str]], set[tuple[str, str]]],
    extra_seeds: tuple[tuple[int, int, str], ...] = (),
    head_pips: tuple[str, ...] = (),
) -> str | None:
    """Replace only the final terminal PIP to old_dst via an observed-legal CLB BFS path."""
    tiles, arcs, used = idx
    s_p, e_p, blk = find_net_block(text, pad, pin)
    kept = re.sub(rf"  pip {re.escape(tile)} [^,\n]+ (?:->|=-) {re.escape(old_dst)} ,\s*\n", "", blk)
    if kept == blk:
        return None
    if old_dst == "IOIS_G3_B0":
        # Remove any stale W2BEG4 leaf stub left on the same LIOIS tile
        kept = re.sub(rf"  pip {re.escape(tile)} [^,\n]+ -> W2BEG4 ,\s*\n", "", kept)
    target_tile = tiles.get((dst_x, dst_y))
    if not target_tile or (target_tile, dst_wire) in used:
        return None

    heap: list[tuple[int, int, int, tuple[int, int, str]]] = []
    best_g: dict[tuple[int, int, str], int] = {}
    parent: dict[tuple[int, int, str], tuple[tuple[int, int, str] | None, str | None]] = {}
    tie = 0

    def push(x: int, y: int, w: str) -> None:
        nonlocal tie
        if (x, y) not in tiles:
            return
        if abs(x - dst_x) > 24 or abs(y - dst_y) > 24:
            return
        st = (x, y, w)
        if st not in parent:
            parent[st] = (None, None)
            best_g[st] = 0
            tie += 1
            heapq.heappush(heap, (abs(x - dst_x) + abs(y - dst_y), 0, tie, st))

    for sx, sy, sw in extra_seeds:
        push(sx, sy, sw)

    for m in _PIP_RE.finditer(kept):
        t, s, d = m.group(1), m.group(2), m.group(3)
        mi = _INT_RE.match(t)
        if not mi:
            continue
        x, y = int(mi.group(1)), int(mi.group(2))
        push(x, y, s)
        if d.startswith("OMUX"):
            push(x, y, d)
        for nx, ny, nw in _step_wire(x, y, d):
            push(nx, ny, nw)

    goal = None
    visited = 0
    while heap and visited < 40000:
        _, g, _, cur = heapq.heappop(heap)
        if g > best_g.get(cur, 1 << 30):
            continue
        cx, cy, cw = cur
        visited += 1
        ctile = tiles[(cx, cy)]
        for ow in arcs.get(cw, ()):
            if ctile.startswith("BRAM") and not ow.startswith("W2"):
                continue
            if (ctile, ow) in used:
                continue
            if cx == dst_x and cy == dst_y and ow == dst_wire:
                goal = (cur, f"{ctile} {cw} -> {ow}")
                break
            ng = g + 1
            for nx, ny, nw in _step_wire(cx, cy, ow):
                if (nx, ny) not in tiles or tiles[(nx, ny)].startswith("BRAM"):
                    continue
                if len(ow) >= 2 and ow[1] == "6" and (ny <= 38) != (cy <= 38):
                    continue
                if abs(nx - dst_x) > 24 or abs(ny - dst_y) > 24:
                    continue
                nst = (nx, ny, nw)
                if ng < best_g.get(nst, 1 << 30):
                    best_g[nst] = ng
                    parent[nst] = (cur, f"{ctile} {cw} -> {ow}")
                    tie += 1
                    heapq.heappush(heap, (ng + abs(nx - dst_x) + abs(ny - dst_y), ng, tie, nst))
        if goal is not None:
            break

    if goal is None:
        return None

    path = [goal[1]]
    st_cur: tuple[int, int, str] | None = goal[0]
    while st_cur is not None:
        prev_st, pip_str = parent[st_cur]
        if prev_st is None or pip_str is None:
            break
        path.append(pip_str)
        st_cur = prev_st
    path.reverse()

    kept_pips = [(m.group(1), m.group(2), m.group(3)) for m in _PIP_RE.finditer(kept)]
    # Prune dangling upstream double/hex/OMUX leaf stubs left by removing the old terminal PIP
    def _prune_antennas(pips: list[tuple[str, str, str]]) -> list[tuple[str, str, str]]:
        cur = list(pips)
        while True:
            same_src = {(t, s) for (t, s, _) in cur}
            wire_src: set[tuple[int, int, str]] = set()
            for t, s, _ in cur:
                mt = _INT_RE.match(t) or re.search(r"_X(\d+)Y(\d+)$", t)
                if mt and re.match(r"^[WENS][26](?:MID|END)(?:_[NSEW])?\d+$", s):
                    x0, y0 = int(mt.group(1)), int(mt.group(2))
                    wire_src.add((x0, y0, s))
                    ms = re.match(r"^([WENS][26](?:MID|END))_([NSEW])(\d+)$", s)
                    if ms:
                        sx, sy = _DIR_XY[ms.group(2)]
                        wire_src.add((x0 - sx, y0 - sy, f"{ms.group(1)}{ms.group(3)}"))
            drop: set[tuple[str, str, str]] = set()
            for p in cur:
                t, s, d = p
                if t.startswith("LTERM") and d.startswith("LTERM_"):
                    if not any(s2 == d or s2 == d[6:] for (_, s2, _) in cur):
                        drop.add(p)
                    continue
                if re.match(r"^L[HV]\d+$", d):
                    if not any(s2.startswith(d[:2]) for (_, s2, _) in cur):
                        drop.add(p)
                    continue
                if re.match(r"^OMUX(\d+)$", d):
                    oi = d[4:]
                    if not any(re.match(rf"^OMUX(?:_[NSEW]{{1,2}})?{oi}$", s2) for (_, s2, _) in cur):
                        drop.add(p)
                    continue
                if re.match(r"^[WENS]6BEG(\d+)$", d):
                    mt = _INT_RE.match(t) or re.search(r"_X(\d+)Y(\d+)$", t)
                    dr, idx_s = d[0], d[5:]
                    pat_hex = re.compile(rf"^{dr}6(?:MID|END)(?:_[NSEW])?{idx_s}$")
                    if mt:
                        x0, y0 = int(mt.group(1)), int(mt.group(2))
                        has_ds = False
                        for t2, s2, _ in cur:
                            if not pat_hex.match(s2):
                                continue
                            mt2 = _INT_RE.match(t2) or re.search(r"_X(\d+)Y(\d+)$", t2)
                            if not mt2:
                                has_ds = True
                                break
                            x2, y2 = int(mt2.group(1)), int(mt2.group(2))
                            if (
                                (dr == "W" and x2 < x0)
                                or (dr == "E" and x2 > x0)
                                or (dr == "N" and y2 > y0)
                                or (dr == "S" and y2 < y0)
                            ):
                                has_ds = True
                                break
                        if not has_ds:
                            drop.add(p)
                    elif not any(pat_hex.match(s2) for (_, s2, _) in cur):
                        drop.add(p)
                    continue
                if not _BEG_RE.match(d) or (t, d) in same_src:
                    continue
                mt = _INT_RE.match(t) or re.search(r"_X(\d+)Y(\d+)$", t)
                if mt and any(step in wire_src for step in _step_wire(int(mt.group(1)), int(mt.group(2)), d)):
                    continue
                drop.add(p)
            if not drop:
                return cur
            for t, _, d in drop:
                used.discard((t, d))
            cur = [p for p in cur if p not in drop]

    added = list(head_pips) + path + tail_pips
    added_tuples = []
    for p in added:
        mp = re.match(r"^(\S+)\s+(\S+)\s*->\s*(\S+)$", p)
        if mp:
            added_tuples.append((mp.group(1), mp.group(2), mp.group(3)))
            used.add((mp.group(1), mp.group(3)))
    final_pips = _prune_antennas(kept_pips + added_tuples)
    hdr = kept[: kept.find("  pip ") if "  pip " in kept else kept.rfind(";")]
    body = "".join(f"  pip {t} {s} -> {d} , \n" for (t, s, d) in final_pips) + "  ;"
    return text[:s_p] + hdr + body + text[e_p:]


def strip_iob_ff_and_switch_o2(text: str, pad: str, tile: str, removed_bels: list[str]) -> str:
    """Convert an MII TX pad to combinational OMUX::O2 (avoiding stuck-HIGH IOIS_G3_B1)."""
    m_inst = re.search(r'(inst\s+"' + re.escape(pad) + r'"\s+"IOB",[^;]*?;)', text, re.DOTALL)
    if not m_inst:
        raise SystemExit(f'ERROR: IOB inst "{pad}" not found')
    iblk = m_inst.group(1)

    if "OMUX::OFF1" in iblk:
        for mb in re.finditer(r"OFF[12]:(\S+):#FF", iblk):
            removed_bels.append(mb.group(1).replace("\\:", ":"))
        iblk = iblk.replace("O1INV::O1", "O1INV::#OFF", 1)
        iblk = iblk.replace("O1_DDRMUX::1", "O1_DDRMUX::#OFF", 1)
        iblk = re.sub(r"OFF1:\S+:#FF", "OFF1::#OFF", iblk, count=1)
        iblk = iblk.replace("OFF1_INIT_ATTR::INIT0", "OFF1_INIT_ATTR::#OFF", 1)
        iblk = iblk.replace("OTCLK1INV::OTCLK1", "OTCLK1INV::#OFF", 1)
        iblk = iblk.replace("O2INV::#OFF", "O2INV::O2", 1)
        iblk = iblk.replace("O2_DDRMUX::1", "O2_DDRMUX::#OFF", 1)
        iblk = re.sub(r"OFF2:\S+:#FF", "OFF2::#OFF", iblk, count=1)
        iblk = iblk.replace("OFF2_INIT_ATTR::INIT0", "OFF2_INIT_ATTR::#OFF", 1)
        iblk = iblk.replace("OMUX::OFF1", "OMUX::O2", 1)
        iblk = iblk.replace("OTCLK2INV::OTCLK2", "OTCLK2INV::#OFF", 1)
    elif "OMUX::OFF2" in iblk:
        for mb in re.finditer(r"OFF2:(\S+):#FF", iblk):
            removed_bels.append(mb.group(1).replace("\\:", ":"))
        iblk = iblk.replace("O2_DDRMUX::1", "O2_DDRMUX::#OFF", 1)
        iblk = re.sub(r"OFF2:\S+:#FF", "OFF2::#OFF", iblk, count=1)
        iblk = iblk.replace("OFF2_INIT_ATTR::INIT0", "OFF2_INIT_ATTR::#OFF", 1)
        iblk = iblk.replace("OMUX::OFF2", "OMUX::O2", 1)
        iblk = iblk.replace("OTCLK2INV::OTCLK2", "OTCLK2INV::#OFF", 1)
    elif "OMUX::O1" in iblk:
        iblk = iblk.replace("O1INV::O1", "O1INV::#OFF", 1)
        iblk = iblk.replace("O2INV::#OFF", "O2INV::O2", 1)
        iblk = iblk.replace("OMUX::O1", "OMUX::O2", 1)
    elif "OMUX::O2" not in iblk:
        raise SystemExit(f"ERROR: unexpected OMUX mode on {pad}:\n{iblk}")

    text = text[: m_inst.start(1)] + iblk + text[m_inst.end(1) :]

    for clk_pin, pip_dst in (("OTCLK1", "OTCLK11"), ("OTCLK2", "OTCLK21")):
        if has_inpin(text, pad, clk_pin):
            sc, ec, cblk = find_net_block(text, pad, clk_pin)
            cblk, _ = re.subn(rf'  inpin\s+"{re.escape(pad)}"\s+{clk_pin}\s*,\s*\n', "", cblk, count=1)
            cblk = re.sub(rf"  pip {re.escape(tile)} IOIS_CLK[15] -> {pip_dst}\s*,\s*\n", "", cblk, count=1)
            text = text[:sc] + cblk + text[ec:]

    if has_inpin(text, pad, "O1"):
        sd, ed, dblk = find_net_block(text, pad, "O1")
        dblk, cnt = re.subn(rf'inpin\s+"{re.escape(pad)}"\s+O1\s*,', f'inpin "{pad}" O2 ,', dblk, count=1)
        if cnt != 1:
            raise SystemExit(f"ERROR: failed renaming {pad}.O1 -> O2")
        # Clear old routing and seed terminal arc onto IOIS_G4_B1 so par -k routes cleanly
        idx = dblk.find("  pip ")
        if idx < 0:
            idx = dblk.rfind(";")
        body = f"  pip {tile} W2MID7 -> IOIS_G4_B1 , \n  ;"
        text = text[:sd] + dblk[:idx] + body + text[ed:]

    return text


def strip_iob_ff_o1(text: str, pad: str, tile: str, removed_bels: list[str]) -> str:
    """Keep eth_txd[2..3]/eth_txen combinational on OMUX::O1 to match eth_txd[0..1] latency."""
    m_inst = re.search(r'(inst\s+"' + re.escape(pad) + r'"\s+"IOB",[^;]*?;)', text, re.DOTALL)
    if not m_inst:
        return text
    iblk = m_inst.group(1)
    if "OMUX::OFF1" in iblk:
        for mb in re.finditer(r"OFF1:(\S+):#FF", iblk):
            removed_bels.append(mb.group(1).replace("\\:", ":"))
        iblk = iblk.replace("O1_DDRMUX::1", "O1_DDRMUX::#OFF", 1)
        iblk = re.sub(r"OFF1:\S+:#FF", "OFF1::#OFF", iblk, count=1)
        iblk = iblk.replace("OFF1_INIT_ATTR::INIT0", "OFF1_INIT_ATTR::#OFF", 1)
        iblk = iblk.replace("OMUX::OFF1", "OMUX::O1", 1)
        iblk = iblk.replace("OTCLK1INV::OTCLK1", "OTCLK1INV::#OFF", 1)
        text = text[: m_inst.start(1)] + iblk + text[m_inst.end(1) :]
    if has_inpin(text, pad, "OTCLK1"):
        sc, ec, cblk = find_net_block(text, pad, "OTCLK1")
        cblk, _ = re.subn(rf'  inpin\s+"{re.escape(pad)}"\s+OTCLK1\s*,\s*\n', "", cblk, count=1)
        cblk = re.sub(rf"  pip {re.escape(tile)} IOIS_CLK1 -> OTCLK10\s*,\s*\n", "", cblk, count=1)
        text = text[:sc] + cblk + text[ec:]
    return text


def main() -> int:
    if len(sys.argv) != 4:
        sys.stderr.write(f"Usage: {sys.argv[0]} <in.ncd> <in.pcf> <out.ncd>\n")
        return 2

    in_ncd, in_pcf, out_ncd = sys.argv[1], sys.argv[2], sys.argv[3]
    removed_bels: list[str] = []

    with tempfile.TemporaryDirectory(prefix="pano5250_g1_") as tmp:
        xdl_in = os.path.join(tmp, "in.xdl")
        xdl_mod = os.path.join(tmp, "mod.xdl")
        ncd_mod = os.path.join(tmp, "mod.ncd")
        ncd_par = os.path.join(tmp, "par.ncd")
        xdl_chk = os.path.join(tmp, "chk.xdl")

        run_cmd(["xdl", "-ncd2xdl", in_ncd, xdl_in])
        with open(xdl_in, "r", encoding="utf-8") as f:
            text = f.read()

        need_par = False

        # Helper to force a known-good terminal arc when not already present
        def ensure_route(inst: str, pin: str, ok_arcs: tuple[str, ...], seed_pips: list[str]) -> None:
            nonlocal text, need_par
            if not has_inpin(text, inst, pin):
                return
            _, _, blk = find_net_block(text, inst, pin)
            if any(f"pip {arc}" in blk for arc in ok_arcs):
                return
            # Free any competing net occupying a destination wire of seed_pips
            for sp in seed_pips:
                mp = re.match(r"^(\S+)\s+(\S+)\s*->\s*(\S+)$", sp)
                if not mp:
                    continue
                t, _, d = mp.group(1), mp.group(2), mp.group(3)
                pat_comp = re.compile(rf"pip {re.escape(t)} [^,\n]+ -> {re.escape(d)} ,")
                _, _, cur_blk = find_net_block(text, inst, pin)
                for mb in list(re.finditer(r'(net\s+"[^"]+"[^;]*?;)', text, re.S)):
                    btxt = mb.group(1)
                    if btxt == cur_blk:
                        continue
                    if pat_comp.search(btxt):
                        bnew = re.sub(r"^  pip [^\n]*\n", "", btxt, flags=re.M)
                        text = text[: mb.start(1)] + bnew + text[mb.end(1) :]
                        print(f"g1_route_patch: cleared competing net on {t} {d} for {inst}.{pin}")
                        break
            print(f"g1_route_patch: steering {inst}.{pin} -> {seed_pips[-1]}")
            text = replace_net_pips(text, inst, pin, seed_pips)
            need_par = True

        # 1. Left-edge ICS307, UART, and VGA sync routes
        def ensure_uart_txd() -> None:
            nonlocal text
            if not has_inpin(text, "uart_txd", "O1"):
                return
            su_i, eu_i, blk_u = find_net_block(text, "uart_txd", "O1")
            if (
                "pip LIOIS_X0Y68 S2MID3 -> IOIS_G3_B1" in blk_u
                or "pip LIOIS_X0Y68 W2END2 -> IOIS_G3_B1" in blk_u
            ):
                return
            blk_u2 = re.sub(r"  pip LIOIS_X0Y68 [^,\n]+ -> W2BEG2 ,\s*\n", "", blk_u)
            t_u = text[:su_i] + blk_u2 + text[eu_i:]
            res_u = splice_clb_wire(
                t_u,
                "uart_txd",
                "O1",
                1,
                69,
                "W2BEG3",
                "LIOIS_X0Y68",
                "IOIS_G3_B1",
                ["LIOIS_X0Y69 W2MID3 -> S2BEG3", "LIOIS_X0Y68 S2MID3 -> IOIS_G3_B1"],
                build_clb_index(t_u),
            )
            if res_u is not None:
                text = res_u
                print("g1_route_patch: BFS-spliced uart_txd.O1 -> LIOIS_X0Y68 S2MID3 -> IOIS_G3_B1")
                return
            ensure_route(
                "uart_txd", "O1",
                ("LIOIS_X0Y68 S2MID3 -> IOIS_G3_B1", "LIOIS_X0Y68 W2END2 -> IOIS_G3_B1"),
                [
                    "CLB_X2Y69 YQ3 -> OMUX6",
                    "CLB_X1Y69 OMUX_W6 -> W2BEG3",
                    "LIOIS_X0Y69 W2MID3 -> S2BEG3",
                    "LIOIS_X0Y68 S2MID3 -> IOIS_G3_B1",
                ],
            )

        ensure_uart_txd()
        ensure_route(
            "idt_sclk", "O1",
            (
                "LIOIS_BRK_X0Y54 S2MID3 -> IOIS_G3_B1",
                "LIOIS_BRK_X0Y54 W2BEG2 -> IOIS_G3_B1",
                "LIOIS_BRK_X0Y54 W2END2 -> IOIS_G3_B1",
            ),
            ["LIBUFS_X0Y55 W2MID3 -> S2BEG3", "LIOIS_BRK_X0Y54 S2MID3 -> IOIS_G3_B1"],
        )
        if has_inpin(text, "idt_data", "O1"):
            sd_i, ed_i, blk_id = find_net_block(text, "idt_data", "O1")
            if (
                "pip LIOIS_BRK_X0Y54 S2BEG4 -> IOIS_G3_B0" not in blk_id
                and "pip LIOIS_X0Y53 W6END4 -> N2BEG5 ," in blk_id
            ):
                blk_id2 = blk_id.replace("  pip LIOIS_X0Y53 W6END4 -> N2BEG5 , \n", "", 1)
                text_try = text[:sd_i] + blk_id2 + text[ed_i:]
                res_id = splice_clb_wire(
                    text_try,
                    "idt_data",
                    "O1",
                    1,
                    54,
                    "W2BEG4",
                    "LIOIS_BRK_X0Y54",
                    "IOIS_G3_B0",
                    [
                        "LIOIS_BRK_X0Y54 W2MID4 -> S2BEG4",
                        "LIOIS_BRK_X0Y54 S2BEG4 -> IOIS_G3_B0",
                    ],
                    build_clb_index(text_try),
                    extra_seeds=((1, 53, "E2MID4"), (2, 53, "E2END4")),
                    head_pips=("LIOIS_X0Y53 W6END4 -> E2BEG4",),
                )
                if res_id is not None:
                    text = res_id
                    print("g1_route_patch: BFS-spliced idt_data.O1 -> LIOIS_BRK_X0Y54 S2BEG4 -> IOIS_G3_B0")
        ensure_route(
            "idt_data", "O1",
            ("LIOIS_BRK_X0Y54 S2BEG4 -> IOIS_G3_B0",),
            [
                "CLB_X10Y54 YQ3 -> OMUX6",
                "CLB_X9Y54 OMUX_W6 -> W6BEG3",
                "LIOIS_BRK_X0Y54 W6END3 -> S2BEG4",
                "LIOIS_BRK_X0Y54 S2BEG4 -> IOIS_G3_B0",
            ],
        )
        if has_inpin(text, "idt_strobe", "O1"):
            ss_i, es_i, blk_st = find_net_block(text, "idt_strobe", "O1")
            if "pip LIOIS_X0Y50 S2END2 -> IOIS_G3_B1" not in blk_st:
                blk_st2 = re.sub(r"  pip CLB_X1Y53 OMUX_S4 -> S6BEG2 ,\s*\n", "", blk_st)
                blk_st2 = re.sub(r"  pip CLB_X1Y50 S6MID2 -> W2BEG2 ,\s*\n", "", blk_st2)
                text_st = text[:ss_i] + blk_st2 + text[es_i:]
                res_st = splice_clb_wire(
                    text_st,
                    "idt_strobe",
                    "O1",
                    1,
                    52,
                    "W2BEG2",
                    "LIOIS_X0Y50",
                    "IOIS_G3_B1",
                    ["LIOIS_X0Y52 W2MID2 -> S2BEG2", "LIOIS_X0Y50 S2END2 -> IOIS_G3_B1"],
                    build_clb_index(text_st),
                )
                if res_st is not None:
                    text = res_st
                    print("g1_route_patch: BFS-spliced idt_strobe.O1 -> LIOIS_X0Y50 S2END2 -> IOIS_G3_B1")
        ensure_route(
            "idt_strobe", "O1",
            ("LIOIS_X0Y50 S2END2 -> IOIS_G3_B1",),
            [
                "CLB_X1Y54 YQ1 -> OMUX4",
                "CLB_X1Y53 OMUX_S4 -> S2BEG2",
                "CLB_X1Y52 S2MID2 -> W2BEG2",
                "LIOIS_X0Y52 W2MID2 -> S2BEG2",
                "LIOIS_X0Y50 S2END2 -> IOIS_G3_B1",
            ],
        )
        if has_inpin(text, "idt_iclk", "O1") and not has_inpin(text, "idt_iclk", "OTCLK1"):
            ensure_route(
                "idt_iclk", "O1",
                ("LIOIS_PCI_X0Y40 S2MID3 -> IOIS_G3_B1", "LIOIS_PCI_X0Y40 N2MID2 -> IOIS_G3_B1"),
                [
                    "LIBUFS_X0Y43 W2MID3 -> S2BEG3",
                    "LIOIS_PCI_X0Y41 S2END3 -> S2BEG3",
                    "LIOIS_PCI_X0Y40 S2MID3 -> IOIS_G3_B1",
                ],
            )
        def ensure_vga_hsync() -> None:
            nonlocal text, need_par
            if not has_inpin(text, "vga_hsync", "O1"):
                return
            sh_i, eh_i, blk_hs = find_net_block(text, "vga_hsync", "O1")
            if "pip LIOIS_X0Y76 W2MID2 -> IOIS_G3_B1" in blk_hs:
                return
            blk_hs2 = re.sub(r"  pip (?:TIOIS_X1Y77|UL_X0Y77) [^\n]*\n", "", blk_hs)
            if blk_hs2 != blk_hs:
                text = text[:sh_i] + blk_hs2 + text[eh_i:]
                _, _, blk_hs = find_net_block(text, "vga_hsync", "O1")
            pat_comp = re.compile(r"pip CLB_X1Y76 [^,\n]+ -> W2BEG2 ,")
            for mb in list(re.finditer(r'(net\s+"[^"]+"[^;]*?;)', text, re.S)):
                btxt = mb.group(1)
                if btxt == blk_hs:
                    continue
                if pat_comp.search(btxt):
                    bnew = re.sub(r"^  pip [^\n]*\n", "", btxt, flags=re.M)
                    text = text[: mb.start(1)] + bnew + text[mb.end(1) :]
                    need_par = True
                    print("g1_route_patch: cleared competing net on CLB_X1Y76 W2BEG2 for vga_hsync.O1")
                    break
            res_hs = splice_clb_wire(
                text,
                "vga_hsync",
                "O1",
                1,
                76,
                "W2BEG2",
                "LIOIS_X0Y76",
                "IOIS_G3_B1",
                ["LIOIS_X0Y76 W2MID2 -> IOIS_G3_B1"],
                build_clb_index(text),
            )
            if res_hs is not None:
                text = res_hs
                print("g1_route_patch: BFS-spliced vga_hsync.O1 -> LIOIS_X0Y76 W2MID2 -> IOIS_G3_B1")
                return
            ensure_route(
                "vga_hsync", "O1",
                ("LIOIS_X0Y76 W2MID2 -> IOIS_G3_B1",),
                ["CLB_X1Y76 W2END2 -> W2BEG2", "LIOIS_X0Y76 W2MID2 -> IOIS_G3_B1"],
            )

        ensure_vga_hsync()
        def ensure_vga_vsync() -> None:
            nonlocal text
            if not has_inpin(text, "vga_vsync", "O1"):
                return
            sv_i, ev_i, blk_vs = find_net_block(text, "vga_vsync", "O1")
            if (
                "pip LIOIS_X0Y74 S2MID4 -> IOIS_G3_B0" in blk_vs
                or "pip LIOIS_X0Y74 S2BEG4 -> IOIS_G3_B0" in blk_vs
            ):
                return
            t_vs = text
            extra_seeds: tuple[tuple[int, int, str], ...] = ()
            head_pips: tuple[str, ...] = ()
            if (
                "pip CLB_X1Y75 YQ0 -> OMUX1 ," in blk_vs
                and "pip LIOIS_X0Y74 OMUX_WS1 -> IOIS_G3_B0 ," in blk_vs
            ):
                blk_vs2 = blk_vs.replace(
                    "pip CLB_X1Y75 YQ0 -> OMUX1 ,",
                    "pip CLB_X1Y75 YQ0 -> OMUX15 ,",
                    1,
                )
                t_vs = text[:sv_i] + blk_vs2 + text[ev_i:]
                extra_seeds = ((1, 75, "LV6"),)
                head_pips = ("CLB_X1Y75 OMUX15 -> LV6",)
            res_vs = splice_clb_wire(
                t_vs,
                "vga_vsync",
                "O1",
                1,
                75,
                "W2BEG4",
                "LIOIS_X0Y74",
                "IOIS_G3_B0",
                ["LIOIS_X0Y75 W2MID4 -> S2BEG4", "LIOIS_X0Y74 S2MID4 -> IOIS_G3_B0"],
                build_clb_index(t_vs),
                extra_seeds=extra_seeds,
                head_pips=head_pips,
            )
            if res_vs is not None:
                text = res_vs
                print("g1_route_patch: BFS-spliced vga_vsync.O1 -> LIOIS_X0Y74 S2MID4 -> IOIS_G3_B0")
                return
            ensure_route(
                "vga_vsync", "O1",
                ("LIOIS_X0Y74 S2MID4 -> IOIS_G3_B0", "LIOIS_X0Y74 S2BEG4 -> IOIS_G3_B0"),
                ["LIOIS_X0Y75 W2MID4 -> S2BEG4", "LIOIS_X0Y74 S2MID4 -> IOIS_G3_B0"],
            )

        def prune_vsync_antenna() -> None:
            nonlocal text
            if not has_inpin(text, "vga_vsync", "O1"):
                return
            sv_i, ev_i, blk_vs = find_net_block(text, "vga_vsync", "O1")
            if (
                "pip TIOIS_X3Y77 S2END4 -> S2BEG4 ," in blk_vs
                and "pip CLB_X3Y76 N6END4 -> S2BEG4 ," in blk_vs
            ):
                blk_vs2 = re.sub(r"  pip CLB_X3Y76 N6END4 -> S2BEG4 ,\s*\n", "", blk_vs)
                if blk_vs2 != blk_vs:
                    text = text[:sv_i] + blk_vs2 + text[ev_i:]
                    print("g1_route_patch: pruned dangling CLB_X3Y76 N6END4 -> S2BEG4 antenna on vga_vsync")

        ensure_vga_vsync()
        prune_vsync_antenna()

        # 2. Top-edge BUFGMUX pixel clock switch (I0, I1, S)
        bufg_pix = find_inst_name(text, ("u_clk_vga.u_bufg_pix", "u_bufg_pix"))
        if bufg_pix:
            def ensure_bufg_pix_i0() -> None:
                nonlocal text, need_par
                if not (bufg_pix and has_inpin(text, bufg_pix, "I0")):
                    return
                _, _, blk_i0 = find_net_block(text, bufg_pix, "I0")
                if any(
                    f"pip {arc}" in blk_i0
                    for arc in (
                        "CLKT_LL_X29Y77 CLKV_W2MID4 -> CLKT_CLKDUB2",
                        "CLKT_LL_X29Y77 CLKV_W2MID5 -> CLKT_CLKDUB2",
                    )
                ):
                    return
                tiles, arcs, used = build_clb_index(text)
                for x in range(29, 34):
                    for y in range(60, 73):
                        tiles.setdefault((x, y), f"CLB_X{x}Y{y}")
                has_by = bool(re.search(r'inpin\s+"[^"]+"\s+BY\s*,', blk_i0))
                has_other_inpin = any(
                    not (m.group(1) == bufg_pix and m.group(2) == "I0")
                    for m in re.finditer(r'inpin\s+"([^"]+)"\s+(\S+)\s*,', blk_i0)
                )
                by_pips = (
                    [
                        "CLB_X8Y56 YQ1 -> OMUX9",
                        "CLB_X8Y56 OMUX9 -> BY1",
                        "CLB_X8Y56 BY1 -> BY_PINWIRE1",
                    ]
                    if has_by
                    else []
                )
                i0_stem = [
                    "CLB_X8Y56 YQ1 -> OMUX12",
                    "CLB_X9Y57 OMUX_NE12 -> E6BEG5",
                    "CLB_X15Y57 E6END5 -> E6BEG5",
                    "CLB_X21Y57 E6END5 -> E6BEG5",
                    "CLB_X27Y57 E6END5 -> E6BEG5",
                    "CLB_X30Y57 E6MID5 -> N6BEG5",
                    "CLB_X30Y63 N6END5 -> N6BEG7",
                ]
                i0_head = by_pips + i0_stem
                i0_tail = [
                    "TTERMCLKA_X32Y77 TTERM_N2MID7 -> TTERM_S2END7",
                    "TIOIS_X32Y77 S2END7 -> W2BEG5",
                    "TIOIS_X30Y77 W2END5 -> W2BEG5",
                    "CLKT_LL_X29Y77 CLKV_W2MID5 -> CLKT_CLKDUB2",
                    "CLKT_LL_X29Y77 CLKT_CLKDUB2 -> CLKT_GCLK2",
                    "CLKT_LL_X29Y77 CLKT_GCLK2 -> CLKT_GCLKIN02",
                ]
                cur_pips = {(m.group(1), m.group(3)) for m in _PIP_RE.finditer(blk_i0)}
                blocked = used - cur_pips
                def _free(pips_chk: list[str]) -> bool:
                    for sp in pips_chk:
                        parts = sp.split()
                        if len(parts) >= 4 and (parts[0], parts[3]) in blocked:
                            return False
                    return True
                if _free(i0_stem[5:]) and _free(i0_tail):
                    q: list[tuple[tuple[int, int, str], list[str]]] = [((30, 69, "N6END7"), [])]
                    seen = {(30, 69, "N6END7")}
                    bridge: list[str] | None = None
                    while q and bridge is None:
                        (cx, cy, cw), bp = q.pop(0)
                        ct = tiles[(cx, cy)]
                        for ow in arcs.get(cw, ()):
                            if (ct, ow) in blocked:
                                continue
                            if cx == 32 and cy == 72 and ow == "N2BEG7":
                                bridge = bp + [f"{ct} {cw} -> {ow}"]
                                break
                            for nx, ny, nw in _step_wire(cx, cy, ow):
                                if (nx, ny) not in tiles or tiles[(nx, ny)].startswith("BRAM"):
                                    continue
                                if len(ow) >= 2 and ow[1] == "6" and (ny <= 38) != (cy <= 38):
                                    continue
                                if abs(nx - 32) > 8 or abs(ny - 72) > 12:
                                    continue
                                if (nx, ny, nw) not in seen:
                                    seen.add((nx, ny, nw))
                                    q.append(((nx, ny, nw), bp + [f"{ct} {cw} -> {ow}"]))
                    if bridge is not None:
                        text = replace_net_pips(text, bufg_pix, "I0", i0_head + bridge + i0_tail)
                        if not has_by and has_other_inpin:
                            need_par = True
                        print("g1_route_patch: BFS-spliced u_clk_vga.u_bufg_pix.I0 -> CLKT_LL_X29Y77 CLKV_W2MID5 -> CLKT_CLKDUB2")
                        return
                ensure_route(
                    bufg_pix, "I0",
                    (
                        "CLKT_LL_X29Y77 CLKV_W2MID4 -> CLKT_CLKDUB2",
                        "CLKT_LL_X29Y77 CLKV_W2MID5 -> CLKT_CLKDUB2",
                    ),
                    by_pips + [
                        "CLB_X8Y56 YQ1 -> OMUX12",
                        "CLB_X9Y57 OMUX_NE12 -> E6BEG5",
                        "CLB_X15Y57 E6END5 -> E6BEG5",
                        "CLB_X21Y57 E6END5 -> E6BEG5",
                        "CLB_X27Y57 E6END5 -> E6BEG5",
                        "CLB_X30Y57 E6MID5 -> N6BEG5",
                        "CLB_X30Y63 N6END5 -> N6BEG7",
                        "CLB_X30Y69 N6END7 -> N2BEG7",
                        "CLB_X30Y71 N2END7 -> N2BEG7",
                        "TIOIS_X30Y77 N2END_N7 -> E2BEG0",
                        "CLB_X32Y72 E2END_S0 -> N2BEG7",
                        "TTERMCLKA_X32Y77 TTERM_N2MID7 -> TTERM_S2END7",
                        "TIOIS_X32Y77 S2END7 -> W2BEG5",
                        "TIOIS_X30Y77 W2END5 -> W2BEG5",
                        "CLKT_LL_X29Y77 CLKV_W2MID5 -> CLKT_CLKDUB2",
                        "CLKT_LL_X29Y77 CLKT_CLKDUB2 -> CLKT_GCLK2",
                        "CLKT_LL_X29Y77 CLKT_GCLK2 -> CLKT_GCLKIN02",
                    ],
                )

            ensure_bufg_pix_i0()
            ensure_route(
                bufg_pix, "I1",
                ("CLKT_LL_X29Y77 CLKV_W2END7 -> CLKT_CLKDUB3",),
                [
                    "CLKT_LL_X29Y77 CLKV_W2END7 -> CLKT_CLKDUB3",
                    "CLKT_LL_X29Y77 CLKT_CLKDUB3 -> CLKT_GCLK3",
                    "CLKT_LL_X29Y77 CLKT_GCLK3 -> CLKT_GCLKIN12",
                    "TIOIS_X31Y77 N2MID7 -> W2BEG7",
                ],
            )
            # Clear any competing net occupying bufg_pix.S E2BEG4/N2BEG4/W2BEG4/N6BEG4 path before pinning S
            def ensure_bufg_pix_s() -> None:
                nonlocal text, need_par
                if not (bufg_pix and has_inpin(text, bufg_pix, "S")):
                    return
                _, _, blk_s = find_net_block(text, bufg_pix, "S")
                if "pip CLKT_LL_X29Y77 CLKV_E2BEG4 -> CLKT_SELDUB2" in blk_s:
                    return
                for chk_tile, chk_wire in (
                    ("CLB_X24Y70", "E6BEG5"),
                    ("TIBUFS_X29Y77", "E2BEG4"),
                    ("DCM_TL_CENTER_X29Y76", "N2BEG4"),
                    ("DCM_TR_CENTER_X30Y76", "W2BEG4"),
                    ("CLB_X30Y70", "N6BEG4"),
                ):
                    pat_comp = re.compile(rf"pip {re.escape(chk_tile)} [^,\n]+ -> {re.escape(chk_wire)} ,")
                    _, _, blk_s = find_net_block(text, bufg_pix, "S")
                    for mb in list(re.finditer(r'(net\s+"[^"]+"[^;]*?;)', text, re.S)):
                        btxt = mb.group(1)
                        if btxt == blk_s:
                            continue
                        if pat_comp.search(btxt):
                            bnew = re.sub(r"^  pip [^\n]*\n", "", btxt, flags=re.M)
                            text = text[: mb.start(1)] + bnew + text[mb.end(1) :]
                            print(f"g1_route_patch: cleared competing net on {chk_tile} {chk_wire} for {bufg_pix}.S")
                            break
                print(f"g1_route_patch: steering {bufg_pix}.S -> CLKT_SELDUB2")
                text = replace_net_pips(
                    text, bufg_pix, "S",
                    [
                        "CLB_X23Y69 YQ1 -> OMUX12",
                        "CLB_X24Y70 OMUX_NE12 -> E6BEG5",
                        "CLB_X30Y70 E6END5 -> N6BEG4",
                        "DCM_TR_CENTER_X30Y76 N6MID4 -> W2BEG4",
                        "DCM_TL_CENTER_X29Y76 W2MID4 -> N2BEG4",
                        "TIBUFS_X29Y77 N2MID4 -> E2BEG4",
                        "CLKT_LL_X29Y77 CLKV_E2BEG4 -> CLKT_SELDUB2",
                    ],
                )
                need_par = True

            ensure_bufg_pix_s()

        # 3. Ethernet & USB left-edge IOIS_G3_B0 and MDIO tristate pads
        eth_b0_pads = (
            ("eth_rst_n",  "LIOIS_CLK_PCI_X0Y38"),
            ("eth_mdc",    "LIOIS_X0Y2"),
            ("eth_mdio",   "LIOIS_X0Y26"),
            ("eth_txen",   "LIOIS_X0Y4"),
            ("eth_txd[2]", "LIOIS_X0Y20"),
            ("eth_txd[3]",   "LIOIS_X0Y12"),
            ("usb_clkin",    "LIOIS_PCI_X0Y36"),
            ("uhub_reset_n", "LIOIS_X0Y46"),
        )
        idx_state: tuple[dict[tuple[int, int], str], dict[str, set[str]], set[tuple[str, str]]] | None = None

        def ensure_g3_b0(pad: str, tile: str) -> None:
            nonlocal text, need_par, idx_state
            if not has_inpin(text, pad, "O1"):
                return
            s_p, e_p, blk = find_net_block(text, pad, "O1")
            if f"pip {tile} S2BEG4 -> IOIS_G3_B0" in blk:
                return
            for src_w in ("W2MID4", "S2END4"):
                old_arc = f"pip {tile} {src_w} -> IOIS_G3_B0 ,"
                if old_arc in blk:
                    new_blk = blk.replace(
                        old_arc,
                        f"pip {tile} {src_w} -> S2BEG4 , \n  pip {tile} S2BEG4 -> IOIS_G3_B0 ,",
                        1,
                    )
                    text = text[:s_p] + new_blk + text[e_p:]
                    print(f"g1_route_patch: spliced {pad}.O1 in-place ({src_w} -> S2BEG4 -> IOIS_G3_B0)")
                    return
            mt = re.search(r"X0Y(\d+)$", tile)
            if mt:
                dst_y = int(mt.group(1))
                # Free any competing net holding (tile, S2BEG4), (tile, E2BEG4), or (CLB_X1Y{dst_y}, W2BEG4)
                s_p, e_p, blk = find_net_block(text, pad, "O1")
                bounce_src = None
                if f"pip {tile} S2END6 -> W2BEG4 ," in blk:
                    bounce_src = "S2END6"
                elif f"pip {tile} N2MID4 -> IOIS_G3_B0 ," in blk:
                    bounce_src = "N2MID4"
                free_list = [(tile, "S2BEG4"), (f"CLB_X1Y{dst_y}", "W2BEG4")]
                if bounce_src is not None:
                    free_list.append((tile, "E2BEG4"))
                if bounce_src == "N2MID4":
                    free_list.append((f"CLB_X2Y{dst_y}", "N2BEG3"))
                for chk_tile, chk_wire in free_list:
                    pat_comp = re.compile(rf"pip {re.escape(chk_tile)} [^,\n]+ -> {re.escape(chk_wire)} ,")
                    s_p, e_p, blk = find_net_block(text, pad, "O1")
                    for mb in list(re.finditer(r'(net\s+"[^"]+"[^;]*?;)', text, re.S)):
                        btxt = mb.group(1)
                        if btxt == blk:
                            continue
                        if pat_comp.search(btxt):
                            bnew = re.sub(r"^  pip [^\n]*\n", "", btxt, flags=re.M)
                            text = text[: mb.start(1)] + bnew + text[mb.end(1) :]
                            idx_state = None
                            need_par = True
                            print(f"g1_route_patch: cleared competing net on {chk_tile} {chk_wire} for {pad}.O1")
                            break
                if idx_state is None:
                    idx_state = build_clb_index(text)
                extra_seeds: tuple[tuple[int, int, str], ...] = ()
                head_pips: tuple[str, ...] = ()
                if bounce_src is not None:
                    extra_seeds = ((1, dst_y, "E2MID4"), (2, dst_y, "E2END4"))
                    head_pips = (f"{tile} {bounce_src} -> E2BEG4",)
                res = splice_clb_wire(
                    text,
                    pad,
                    "O1",
                    1,
                    dst_y,
                    "W2BEG4",
                    tile,
                    "IOIS_G3_B0",
                    [f"{tile} W2MID4 -> S2BEG4", f"{tile} S2BEG4 -> IOIS_G3_B0"],
                    idx_state,
                    extra_seeds=extra_seeds,
                    head_pips=head_pips,
                )
                if res is not None:
                    text = res
                    print(f"g1_route_patch: BFS-spliced {pad}.O1 -> {tile} S2BEG4 -> IOIS_G3_B0")
                    return
                if dst_y + 2 <= 76:
                    m_up = re.search(rf"\b(LIOIS\w*_X0Y{dst_y + 2})\b", text)
                    if m_up and (m_up.group(1), "S2BEG4") not in idx_state[2]:
                        up_tile = m_up.group(1)
                        res = splice_clb_wire(
                            text,
                            pad,
                            "O1",
                            1,
                            dst_y + 2,
                            "W2BEG4",
                            tile,
                            "IOIS_G3_B0",
                            [
                                f"{up_tile} W2MID4 -> S2BEG4",
                                f"{tile} S2END4 -> S2BEG4",
                                f"{tile} S2BEG4 -> IOIS_G3_B0",
                            ],
                            idx_state,
                        )
                        if res is not None:
                            text = res
                            print(f"g1_route_patch: BFS-spliced {pad}.O1 -> {up_tile} -> {tile} S2BEG4 -> IOIS_G3_B0")
                            return
            print(f"g1_route_patch: steering {pad}.O1 -> {tile} S2BEG4 -> IOIS_G3_B0")
            text = replace_net_pips(text, pad, "O1", [f"{tile} W2MID4 -> S2BEG4", f"{tile} S2BEG4 -> IOIS_G3_B0"])
            idx_state = None
            need_par = True

        for pad, tile in eth_b0_pads:
            ensure_g3_b0(pad, tile)

        def ensure_mdio_t1() -> None:
            nonlocal text, need_par, idx_state
            if not has_inpin(text, "eth_mdio", "T1"):
                return
            s_p, e_p, blk = find_net_block(text, "eth_mdio", "T1")
            if "pip LIOIS_X0Y26 S2BEG6 -> IOIS_G1_B0" in blk:
                return
            for src_w in ("W2MID6", "S2END6"):
                old_arc = f"pip LIOIS_X0Y26 {src_w} -> IOIS_G1_B0 ,"
                if old_arc in blk:
                    new_blk = blk.replace(
                        old_arc,
                        f"pip LIOIS_X0Y26 {src_w} -> S2BEG6 , \n  pip LIOIS_X0Y26 S2BEG6 -> IOIS_G1_B0 ,",
                        1,
                    )
                    text = text[:s_p] + new_blk + text[e_p:]
                    print(f"g1_route_patch: spliced eth_mdio.T1 in-place ({src_w} -> S2BEG6 -> IOIS_G1_B0)")
                    return
            for chk_tile, chk_wire in (("LIOIS_X0Y26", "S2BEG6"), ("CLB_X1Y26", "W2BEG6")):
                pat_comp = re.compile(rf"pip {re.escape(chk_tile)} [^,\n]+ -> {re.escape(chk_wire)} ,")
                s_p, e_p, blk = find_net_block(text, "eth_mdio", "T1")
                for mb in list(re.finditer(r'(net\s+"[^"]+"[^;]*?;)', text, re.S)):
                    btxt = mb.group(1)
                    if btxt == blk:
                        continue
                    if pat_comp.search(btxt):
                        bnew = re.sub(r"^  pip [^\n]*\n", "", btxt, flags=re.M)
                        text = text[: mb.start(1)] + bnew + text[mb.end(1) :]
                        idx_state = None
                        need_par = True
                        print(f"g1_route_patch: cleared competing net on {chk_tile} {chk_wire} for eth_mdio.T1")
                        break
            if idx_state is None:
                idx_state = build_clb_index(text)
            res = splice_clb_wire(
                text,
                "eth_mdio",
                "T1",
                1,
                26,
                "W2BEG6",
                "LIOIS_X0Y26",
                "IOIS_G1_B0",
                ["LIOIS_X0Y26 W2MID6 -> S2BEG6", "LIOIS_X0Y26 S2BEG6 -> IOIS_G1_B0"],
                idx_state,
            )
            if res is not None:
                text = res
                print("g1_route_patch: BFS-spliced eth_mdio.T1 -> LIOIS_X0Y26 S2BEG6 -> IOIS_G1_B0")
                return
            y28_targets = (
                (1, 28, "W2BEG6", ["LIOIS_X0Y28 W2MID6 -> S2BEG6", "LIOIS_X0Y26 S2END6 -> S2BEG6", "LIOIS_X0Y26 S2BEG6 -> IOIS_G1_B0"]),
                (2, 28, "W2BEG4", ["LIOIS_X0Y28 W2END4 -> S2BEG6", "LIOIS_X0Y26 S2END6 -> S2BEG6", "LIOIS_X0Y26 S2BEG6 -> IOIS_G1_B0"]),
            )
            if ("LIOIS_X0Y28", "S2BEG6") not in idx_state[2]:
                for dx, dy, dw, tail in y28_targets:
                    res = splice_clb_wire(text, "eth_mdio", "T1", dx, dy, dw, "LIOIS_X0Y26", "IOIS_G1_B0", tail, idx_state)
                    if res is not None:
                        text = res
                        idx_state = None
                        print("g1_route_patch: BFS-spliced eth_mdio.T1 -> LIOIS_X0Y26 S2BEG6 -> IOIS_G1_B0")
                        return
            s_p, e_p, blk = find_net_block(text, "eth_mdio", "T1")
            if "pip CLB_X10Y25 LH12 -> W6BEG7 ," in blk:
                all_targets = (
                    (1, 26, "W2BEG6", ["LIOIS_X0Y26 W2MID6 -> S2BEG6", "LIOIS_X0Y26 S2BEG6 -> IOIS_G1_B0"]),
                ) + y28_targets
                for k in (5, 3, 1):
                    if ("CLB_X10Y25", f"W6BEG{k}") in idx_state[2]:
                        continue
                    b2 = blk.replace("pip CLB_X10Y25 LH12 -> W6BEG7 ,", f"pip CLB_X10Y25 LH12 -> W6BEG{k} ,", 1)
                    b2 = re.sub(r"  pip CLB_X1Y25 W6END7 -> W2BEG7 ,\s*\n", "", b2)
                    b2 = re.sub(r"  pip LIOIS_X0Y25 W2MID7 -> N2BEG7 ,\s*\n", "", b2)
                    t2 = text[:s_p] + b2 + text[e_p:]
                    idx_try = build_clb_index(t2)
                    for dx, dy, dw, tail in all_targets:
                        if dy == 28 and ("LIOIS_X0Y28", "S2BEG6") in idx_try[2]:
                            continue
                        res = splice_clb_wire(
                            t2, "eth_mdio", "T1", dx, dy, dw, "LIOIS_X0Y26", "IOIS_G1_B0", tail,
                            idx_try, extra_seeds=((1, 25, f"W6END{k}"),),
                        )
                        if res is not None:
                            text = res
                            idx_state = None
                            print("g1_route_patch: BFS-spliced eth_mdio.T1 -> LIOIS_X0Y26 S2BEG6 -> IOIS_G1_B0")
                            return
            print("g1_route_patch: steering eth_mdio.T1 -> LIOIS_X0Y26 S2BEG6 -> IOIS_G1_B0")
            text = replace_net_pips(
                text, "eth_mdio", "T1",
                ["LIOIS_X0Y26 W2MID6 -> S2BEG6", "LIOIS_X0Y26 S2BEG6 -> IOIS_G1_B0"],
            )
            idx_state = None
            need_par = True

        def ensure_idt_strobe_by() -> None:
            nonlocal text, need_par, idx_state
            idt_strb_ff = find_inst_name(text, ("u_clk_vga.idt_strobe",))
            if not (idt_strb_ff and has_inpin(text, idt_strb_ff, "BY")):
                return
            sb_i, eb_i, blk_sr = find_net_block(text, idt_strb_ff, "BY")
            if (
                "pip CLB_X1Y54 BX0 =- BY1" not in blk_sr
                and "pip CLB_X1Y54 BX0 -> BY1" not in blk_sr
                and not re.search(r"pip CLB_X1Y54 BX1 (?:->|=-) BY1", blk_sr)
                and not re.search(r"pip LIOIS_BRK_X0Y54 W6(?:MID|END)\d+ -> E2BEG\d+", blk_sr)
            ):
                return
            for chk_tile, chk_wire in (("CLB_X1Y56", "S2BEG4"),):
                pat_comp = re.compile(rf"pip {re.escape(chk_tile)} [^,\n]+ -> {re.escape(chk_wire)} ,")
                sb_i, eb_i, blk_sr = find_net_block(text, idt_strb_ff, "BY")
                for mb in list(re.finditer(r'(net\s+"[^"]+"[^;]*?;)', text, re.S)):
                    btxt = mb.group(1)
                    if btxt == blk_sr:
                        continue
                    if pat_comp.search(btxt):
                        bnew = re.sub(r"^  pip [^\n]*\n", "", btxt, flags=re.M)
                        text = text[: mb.start(1)] + bnew + text[mb.end(1) :]
                        idx_state = None
                        need_par = True
                        print(f"g1_route_patch: cleared competing net on {chk_tile} {chk_wire} for {idt_strb_ff}.BY")
                        break
            sb_i, eb_i, blk_sr = find_net_block(text, idt_strb_ff, "BY")
            blk_sr2 = re.sub(r"  pip CLB_X1Y54 [^,\n]+ -> BX0 ,\s*\n", "", blk_sr)
            blk_sr2 = re.sub(r"  pip CLB_X1Y54 [^,\n]+ -> BX1 ,\s*\n", "", blk_sr2)
            blk_sr2 = re.sub(r"  pip CLB_X1Y54 [^,\n]+ -> BY0 ,\s*\n", "", blk_sr2)
            blk_sr2 = re.sub(r"  pip CLB_X1Y54 [^,\n]+ -> BY2 ,\s*\n", "", blk_sr2)
            blk_sr2 = re.sub(r"  pip LIOIS_BRK_X0Y54 [^,\n]+ -> E2BEG\d+ ,\s*\n", "", blk_sr2)
            extra_seeds: tuple[tuple[int, int, str], ...] = ()
            head_pips: tuple[str, ...] = ()
            if "pip LIOIS_X0Y58 W6END3 -> S2BEG4 ," in blk_sr2:
                blk_sr2 = re.sub(r"  pip LIOIS_X0Y56 [^,\n]+ -> S2BEG2 ,\s*\n", "", blk_sr2)
                blk_sr2 = re.sub(r"  pip LIOIS_X0Y58 [^,\n]+ -> S2BEG4 ,\s*\n", "", blk_sr2)
                extra_seeds = ((1, 58, "E2MID3"), (2, 58, "E2END3"))
                head_pips = ("LIOIS_X0Y58 W6END3 -> E2BEG3",)
            text_sr = text[:sb_i] + blk_sr2 + text[eb_i:]
            res_sr = splice_clb_wire(
                text_sr,
                idt_strb_ff,
                "BY",
                1,
                56,
                "S2BEG4",
                "CLB_X1Y54",
                "BY1",
                ["CLB_X1Y54 S2END4 -> BY1"],
                build_clb_index(text_sr),
                extra_seeds=extra_seeds,
                head_pips=head_pips,
            )
            if res_sr is not None:
                text = res_sr
                idx_state = None
                print(f"g1_route_patch: BFS-spliced {idt_strb_ff}.BY -> CLB_X1Y54 S2END4 -> BY1")

        ensure_idt_strobe_by()
        ensure_mdio_t1()

        # 4. Run pass 1 par -k so pass 2 starts from a legal routed NCD
        if need_par:
            with open(xdl_mod, "w", encoding="utf-8") as f:
                f.write(text)
            run_cmd(["xdl", "-xdl2ncd", "-force", xdl_mod, ncd_mod])
            run_cmd(["par", "-ol", "high", "-k", "-w", ncd_mod, ncd_par, in_pcf])
            run_cmd(["xdl", "-ncd2xdl", ncd_par, xdl_chk])
            with open(xdl_chk, "r", encoding="utf-8") as f:
                text = f.read()
            need_par = False
            idx_state = None
            # Re-splice any eth_b0 pad, uart_txd, vga_hsync, vga_vsync, idt_strobe.BY, or eth_mdio.T1 that pass 1 par -k rerouted
            ensure_uart_txd()
            ensure_vga_hsync()
            ensure_vga_vsync()
            prune_vsync_antenna()
            for pad, tile in eth_b0_pads:
                ensure_g3_b0(pad, tile)
            ensure_idt_strobe_by()
            ensure_mdio_t1()
            if bufg_pix:
                ensure_bufg_pix_i0()
                ensure_bufg_pix_s()

        # 5. Unconditionally tie eth_txer O1_B to local VCC (bottom-left LIOIS IOIS_G3_B1 is stuck HIGH)
        if has_inpin(text, "eth_txer", "O1"):
            se, ee, blk_te = find_net_block(text, "eth_txer", "O1")
            if "pip LIOIS_X0Y4 IOIS_VCC_WIRE -> IOIS_G3_B1" not in blk_te:
                new_te = re.sub(r'  inpin "eth_txer" O1 ,\s*\n', "", blk_te)
                new_te = re.sub(r'  pip LIOIS_X0Y4 [^,\n]+ -> IOIS_G3_B1 ,\s*\n', "", new_te)
                if "  inpin " not in new_te:
                    new_te = re.sub(r"^  pip [^\n]*\n", "", new_te, flags=re.M)
                text = text[:se] + new_te + text[ee:]
                m_te = re.search(r'(inst\s+"eth_txer"[^;]*?;)', text, re.DOTALL)
                if not m_te:
                    raise SystemExit("ERROR: inst eth_txer not found")
                te_new = re.sub(r"\bO1INV::O1\b", "O1INV::O1_B", m_te.group(1), count=1)
                vcc_inst = (
                    '\ninst "XDL_DUMMY_LIOIS_X0Y4_VCC_X1Y5" "VCC",placed LIOIS_X0Y4 VCC_X1Y5  ,\n'
                    '  cfg "_NO_USER_LOGIC:: _VCC_SOURCE::VCCOUT "\n'
                    '  ;\n'
                )
                extra = "" if "XDL_DUMMY_LIOIS_X0Y4_VCC_X1Y5" in text else vcc_inst
                text = text[: m_te.start(1)] + te_new + extra + text[m_te.end(1) :]
                text += (
                    '\nnet "GLOBAL_LOGIC1_ETH_TXER" vcc,\n'
                    '  outpin "XDL_DUMMY_LIOIS_X0Y4_VCC_X1Y5" VCCOUT ,\n'
                    '  inpin "eth_txer" O1 ,\n'
                    '  pip LIOIS_X0Y4 IOIS_VCC_WIRE -> IOIS_G3_B1 ,\n'
                    '  ;\n'
                )
                print("g1_route_patch: tied eth_txer.O1_B to local IOIS_VCC_WIRE")

        # 6. Tie eth_refclk.O2_B and uhub_clkin.O2_B to local VCC if routed via dead OMUX_W* -> IOIS_G4_B0
        def tie_oddr_o2_vcc(pad: str, tile: str) -> None:
            nonlocal text
            if not has_inpin(text, pad, "O2"):
                return
            s0, e0, g0_blk = find_net_block(text, pad, "O2")
            if not re.search(rf"pip {re.escape(tile)} OMUX_W\d+ -> IOIS_G4_B0", g0_blk):
                return
            g0_new = re.sub(rf'  inpin "{re.escape(pad)}" O2 ,\s*\n', "", g0_blk)
            g0_new = re.sub(rf"  pip {re.escape(tile)} OMUX_W\d+ -> IOIS_G4_B0 ,\s*\n", "", g0_new)
            text = text[:s0] + g0_new + text[e0:]
            s1, e1, g1_blk = find_net_block(text, pad, "O1")
            idx = g1_blk.find("  pip ")
            g1_new = g1_blk[:idx] + f'  inpin "{pad}" O2 , \n' + g1_blk[idx:]
            semi = g1_new.rfind(";")
            g1_new = g1_new[:semi] + f"  pip {tile} IOIS_VCC_WIRE -> IOIS_G4_B0 , \n" + g1_new[semi:]
            text = text[:s1] + g1_new + text[e1:]
            m_pad = re.search(r'(inst\s+"' + re.escape(pad) + r'"[^;]*?;)', text, re.DOTALL)
            if m_pad:
                pnew = re.sub(r"\bO2INV::O2\b", "O2INV::O2_B", m_pad.group(1), count=1)
                text = text[: m_pad.start(1)] + pnew + text[m_pad.end(1) :]
            print(f"g1_route_patch: tied {pad}.O2_B to local IOIS_VCC_WIRE")

        tie_oddr_o2_vcc("eth_refclk", "LIOIS_PCI_X0Y40")

        # 7. Move eth_txd[0..1] to combinational OMUX::O2 / IOIS_G4_B1 and match eth_txd[2..3]/eth_txen
        for pad, tile in (("eth_txd[0]", "LIOIS_X0Y12"), ("eth_txd[1]", "LIOIS_X0Y20")):
            if has_inpin(text, pad, "O1"):
                text = strip_iob_ff_and_switch_o2(text, pad, tile, removed_bels)
                print(f"g1_route_patch: switched {pad} to combinational O2 / IOIS_G4_B1")
                need_par = True

        for pad, tile in (("eth_txd[2]", "LIOIS_X0Y20"), ("eth_txd[3]", "LIOIS_X0Y12"), ("eth_txen", "LIOIS_X0Y4")):
            if has_inpin(text, pad, "O1"):
                before = text
                text = strip_iob_ff_o1(text, pad, tile, removed_bels)
                if text != before:
                    print(f"g1_route_patch: set {pad} to combinational O1")

        # Update PCF before pass 2 par if any packed IOB flip-flops were removed
        if removed_bels:
            with open(in_pcf, "r", encoding="utf-8") as f:
                pcf_txt = f.read()
            pcf_new = pcf_txt
            for bel in removed_bels:
                pcf_new = re.sub(r'\bBEL\s+"' + re.escape(bel) + r'"', "", pcf_new)
            if pcf_new != pcf_txt:
                with open(in_pcf, "w", encoding="utf-8") as f:
                    f.write(pcf_new)

        for _ in range(3):
            prune_vsync_antenna()
            with open(xdl_mod, "w", encoding="utf-8") as f:
                f.write(text)
            run_cmd(["xdl", "-xdl2ncd", "-force", xdl_mod, ncd_mod])
            if not need_par:
                chk_text = text
                final_ncd = ncd_mod
                break
            run_cmd(["par", "-ol", "high", "-k", "-w", ncd_mod, ncd_par, in_pcf])
            run_cmd(["xdl", "-ncd2xdl", ncd_par, xdl_chk])
            with open(xdl_chk, "r", encoding="utf-8") as f:
                text = f.read()
            need_par = False
            idx_state = None
            before_fix = text
            ensure_uart_txd()
            ensure_vga_hsync()
            ensure_vga_vsync()
            prune_vsync_antenna()
            for pad, tile in eth_b0_pads:
                ensure_g3_b0(pad, tile)
            ensure_idt_strobe_by()
            ensure_mdio_t1()
            if bufg_pix:
                ensure_bufg_pix_i0()
                ensure_bufg_pix_s()
            if not need_par and text == before_fix:
                chk_text = text
                final_ncd = ncd_par
                break
        else:
            if need_par:
                raise SystemExit("ERROR: g1_route_patch did not converge after 3 par -k passes")
            prune_vsync_antenna()
            with open(xdl_mod, "w", encoding="utf-8") as f:
                f.write(text)
            run_cmd(["xdl", "-xdl2ncd", "-force", xdl_mod, ncd_mod])
            chk_text = text
            final_ncd = ncd_mod

        # 8. Strict verification of all critical routes
        def assert_arc(inst: str, pin: str, ok_arcs: tuple[str, ...]) -> None:
            if not has_inpin(chk_text, inst, pin):
                return
            _, _, blk = find_net_block(chk_text, inst, pin)
            if not any(f"pip {arc}" in blk for arc in ok_arcs):
                raise SystemExit(f"ERROR: bad {inst}.{pin} route:\n{blk}")

        assert_arc("uart_txd", "O1", ("LIOIS_X0Y68 S2MID3 -> IOIS_G3_B1", "LIOIS_X0Y68 W2END2 -> IOIS_G3_B1"))
        assert_arc(
            "idt_sclk", "O1",
            (
                "LIOIS_BRK_X0Y54 S2MID3 -> IOIS_G3_B1",
                "LIOIS_BRK_X0Y54 W2BEG2 -> IOIS_G3_B1",
                "LIOIS_BRK_X0Y54 W2END2 -> IOIS_G3_B1",
            ),
        )
        assert_arc("idt_data", "O1", ("LIOIS_BRK_X0Y54 S2BEG4 -> IOIS_G3_B0",))
        assert_arc("idt_strobe", "O1", ("LIOIS_X0Y50 S2END2 -> IOIS_G3_B1",))
        if has_inpin(chk_text, "idt_iclk", "O1") and not has_inpin(chk_text, "idt_iclk", "OTCLK1"):
            assert_arc(
                "idt_iclk", "O1",
                ("LIOIS_PCI_X0Y40 S2MID3 -> IOIS_G3_B1", "LIOIS_PCI_X0Y40 N2MID2 -> IOIS_G3_B1"),
            )
        assert_arc("vga_hsync", "O1", ("LIOIS_X0Y76 W2MID2 -> IOIS_G3_B1",))
        assert_arc("vga_vsync", "O1", ("LIOIS_X0Y74 S2MID4 -> IOIS_G3_B0", "LIOIS_X0Y74 S2BEG4 -> IOIS_G3_B0"))

        idt_strb_ff = find_inst_name(chk_text, ("u_clk_vga.idt_strobe",))
        if idt_strb_ff and has_inpin(chk_text, idt_strb_ff, "BY"):
            _, _, blk_sr = find_net_block(chk_text, idt_strb_ff, "BY")
            if (
                "pip CLB_X1Y54 BX0 =- BY1" in blk_sr
                or "pip CLB_X1Y54 BX0 -> BY1" in blk_sr
                or re.search(r"pip CLB_X1Y54 BX1 (?:->|=-) BY1", blk_sr)
                or re.search(r"pip LIOIS_BRK_X0Y54 W6(?:MID|END)\d+ -> E2BEG\d+", blk_sr)
            ):
                raise SystemExit(f"ERROR: bad {idt_strb_ff}.BY route:\n{blk_sr}")

        if bufg_pix:
            assert_arc(
                bufg_pix, "I0",
                (
                    "CLKT_LL_X29Y77 CLKV_W2MID4 -> CLKT_CLKDUB2",
                    "CLKT_LL_X29Y77 CLKV_W2MID5 -> CLKT_CLKDUB2",
                ),
            )
            assert_arc(bufg_pix, "I1", ("CLKT_LL_X29Y77 CLKV_W2END7 -> CLKT_CLKDUB3",))
            assert_arc(bufg_pix, "S", ("CLKT_LL_X29Y77 CLKV_E2BEG4 -> CLKT_SELDUB2",))

        if has_inpin(chk_text, "uart_rxd", "SR"):
            raise SystemExit("ERROR: uart_rxd must not use IOB SR pin")
        if has_inpin(chk_text, "vga_hsync", "SR"):
            raise SystemExit("ERROR: vga_hsync must not use IOB SR pin")
        if has_inpin(chk_text, "vga_vsync", "SR"):
            raise SystemExit("ERROR: vga_vsync must not use IOB SR pin")
        if has_inpin(chk_text, "eth_mdio", "SR") or has_inpin(chk_text, "eth_mdio", "OCE"):
            raise SystemExit("ERROR: eth_mdio must not use IOB SR/OCE pins")

        for pad, tile in eth_b0_pads:
            assert_arc(pad, "O1", (f"{tile} S2BEG4 -> IOIS_G3_B0",))
        assert_arc("eth_mdio", "T1", ("LIOIS_X0Y26 S2BEG6 -> IOIS_G1_B0",))
        assert_arc("eth_txer", "O1", ("LIOIS_X0Y4 IOIS_VCC_WIRE -> IOIS_G3_B1",))

        for pad, tile in (("eth_txd[0]", "LIOIS_X0Y12"), ("eth_txd[1]", "LIOIS_X0Y20")):
            if has_inpin(chk_text, pad, "O1"):
                raise SystemExit(f"ERROR: {pad} must use O2, not stuck-HIGH O1")
            if has_inpin(chk_text, pad, "O2"):
                _, _, blk = find_net_block(chk_text, pad, "O2")
                if f"{tile} " not in blk or "-> IOIS_G4_B1" not in blk:
                    raise SystemExit(f"ERROR: bad {pad}.O2 route:\n{blk}")

        bad_w6 = []
        for nm in re.finditer(r'net\s+"([^"]+)"[^;]*?;', chk_text, re.DOTALL):
            for bm in _BAD_LIOIS_W6_RE.finditer(nm.group(0)):
                bad_w6.append(f"{nm.group(1)}: {bm.group(0)}")
        if bad_w6:
            raise SystemExit("ERROR: proven-bad left-edge LIOIS W6 PIP(s) found:\n  " + "\n  ".join(bad_w6))

        with open(final_ncd, "rb") as src, open(out_ncd, "wb") as dst:
            dst.write(src.read())

    print("g1_route_patch: all critical G1 routes verified OK")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
