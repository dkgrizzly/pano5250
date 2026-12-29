# Pano5250 Architecture Specification

## 1. Purpose and Licensing Policy

Pano5250 is a clean-room, MIT-licensed (`SPDX-License-Identifier: MIT`) terminal simulator that emulates the IBM **5250**, **3179**, and **3488** display station family on unmodified Pano Logic FPGA zero clients.

### Clean-Room Rules
- No GPL source code, headers, or instance-specific constraint lines may be copied from `~/panologic/panovnc`, `~/panologic/panos38`, or other copyleft repositories.
- Pin constraint files in `constraints/` are authored fresh from public Pano Logic hardware pinout facts.
- Future third-party dependencies added in M1–M10 must use permissive licenses only (e.g., Apache-2.0 **Hazard3** RV32IMC, MIT **BearSSL** or Apache-2.0 **mbedTLS**).

---

## 2. Target Hardware Matrix & Bring-Up Order

| Priority | Board | FPGA | RAM | Flash | Video Output | Network / USB | Profile Notes |
| :---: | :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| 1 | Pano Logic G2 Rev A/B | `XC6SLX150-2FGG484` (268 BRAMs) | 128 MB DDR2 (2×64 MB) | 16 MB SPI | Dual CH7301C (`DVI0` + `DVI1`), `1280×1024@60Hz` | Marvell 88E1119R GMII, SMSC USB3300 ULPI + USB2514 | Full 8 sessions, dual-head, HW AES-GCM/SHA-256 |
| 2 | Pano Logic G2 Rev C | `XC6SLX100-2FGG484` (172 BRAMs) | 128 MB DDR2 (2×64 MB) | 16 MB SPI | Dual CH7301C (`DVI0` + `DVI1`), `1280×1024@60Hz` | Same as G2 Rev A/B | Same G2 pinout (`pano_g2.ucf`) |
| 3 | Fujitsu DZ22-2 | `XC6SLX150-2FGG484` (268 BRAMs) | 128 MB DDR2 | 16 MB SPI | Internal LCD, native `1680×1050@60Hz` | Same G2 Rev B PCB class | Native `1680×1050` timing + stereo speakers |
| 4 | Pano Logic G1 | `XC3S1600E-5FGG320C` (36 BRAMs, ~14.7K LUT4s) | 32 MB LPDDR | 1 MB SPI | THS8135 VGA DAC + ICS307 clk, `1280×1024@60Hz` | Micrel KSZ8721BL MII, NXP ISP1760BE + USB2513 | Trimmed if needed: single-head VGA, 4 sessions, SW or disabled TLS |

All boards include the Wolfson **WM8750** I2S audio codec for alarm bell and IBM mechanical keyclick synthesis.

---

## 3. System Block Diagram

```text
                       +-------------------------------------------+
                       |           Hazard3 RV32IMC SoC             |
   SPI Flash (PTCF) <--|  Monolithic Firmware (No VFS, No *.pmod)  |
   DDR2 / LPDDR    <-->|  - 5250 Stream & ENPTUI Parser            |
   Debug UART      <-->|  - SBCS EBCDIC Codepage Tables            |
   USB Host (HID)  <-->|  - TN5250/E/S & LPR/TCP-9100 Stack        |
   (104/122-key,       |  - Shared IEEE 802.2 LLC2 Engine          |
    Mouse)             |  - SNA PU 2.0/2.1 + LU 7/1/4 Controller   |
                       |  - 3488 Text Setup Menu                   |
                       +-----+---------------+---------------+-----+
                             |               |               |
                   Cell RAM  |     Raw L2 /  |               | I2S / Ctrl
                   Wr + CSRs |     IPv4 MAC  |               |
                             v               v               v
                +------------------+  +-------------+  +-----------+
                |  RTL 5250 Engine |  | Ethernet    |  | WM8750    |
                |  (Head 0 / 1)    |  | MAC + PHY   |  | Audio     |
                |  - 4096x16 BRAM  |  | (GMII/MII)  |  | Bell/Click|
                |  - 8x16 Font ROM |  +------+------+  +-----------+
                |  - Attr/Cursor   |         |
                |  - Split/OIA/CRT |         v
                +--------+---------+   LAN / AS/400 / Cisco DLSw+
                         |
                         v
               DVI0 / DVI1 (CH7301C) or VGA (THS8135) or LCD (DZ22-2)
```

Architectural principle: keep the SoC firmware minimalist and monolithic (no FAT32 filesystem VFS and no dynamic `*.pmod` plugin loader). Optional hardware AES-GCM/SHA-256 offload is synthesized on G2/DZ22 targets for TN5250S (TLS port 992).

---

## 4. RTL 5250 Display Engine (`rtl/video/`)

The M0 display engine (`pano5250_display.v`) is a fully synchronous, division-free, 3-stage pipelined character generator designed to infer minimal BRAM on both Spartan-6 (`RAMB16BWER`) and Spartan-3E (`RAMB16_S9_S9`).

### 4.1 Video Timings (`pano5250_timing.v`)

| `mode_timing` | Resolution | Pixel Clock | H Active / FP / Sync / BP / Total | H Pol | V Active / FP / Sync / BP / Total | V Pol |
| :---: | :--- | :---: | :--- | :---: | :--- | :---: |
| `0` | `1280×1024@60Hz` | 108.00 MHz | 1280 / 48 / 112 / 248 / 1688 | `+` | 1024 / 1 / 3 / 38 / 1066 | `+` |
| `1` | `1680×1050@60Hz` | 146.25 MHz | 1680 / 104 / 176 / 280 / 2240 | `-` | 1050 / 3 / 6 / 30 / 1089 | `+` |

### 4.2 Character Grid Geometry

Every glyph originates from a single `8×16` monochrome font ROM (`4096 × 8-bit`, 256 glyphs × 16 rows). Counters track `sub_x`, `col`, `sub_y`, `row`, and `row_base_addr` directly to avoid combinational division or multiplication by 9 or 132.

| `mode_132` | Grid (incl. OIA) | Cell Size (px) | Glyph Scaling | Active Grid (px) | Origin `(X_OFF, Y_OFF)` in `1280×1024` | Origin `(X_OFF, Y_OFF)` in `1680×1050` |
| :---: | :--- | :---: | :--- | :---: | :---: | :---: |
| `0` | `25×80` (24 data + row 24 OIA) | `16×32` | 2×H, 2×V | `1280×800` | `(0, 112)` | `(200, 125)` |
| `1` | `28×132` (27 data + row 27 OIA) | `9×32` | 1×H (+1 px gap), 2×V | `1188×896` | `(46, 64)` | `(246, 77)` |

### 4.3 Cell RAM Word Format (`4096 × 16-bit`)

Address mapping: `addr = row * cols + col`, where `cols = 80` (`25×80`, max 2000 cells) or `cols = 132` (`28×132`, max 3696 cells). Both fit inside a single 4096-entry memory.

| Bits | Field | Description |
| :---: | :--- | :--- |
| `[7:0]` | `glyph` | Index into the `8×16` font ROM (`0x00`–`0xFF`) |
| `[10:8]` | `color` | Color index (`0`=Green, `1`=White, `2`=Red, `3`=Turquoise, `4`=Yellow, `5`=Pink, `6`=Blue, `7`=Black) |
| `[11]` | `RI` | Reverse Image — swaps foreground and background |
| `[12]` | `UL` | Underline — sets foreground on glyph row 14 |
| `[13]` | `BL` | Blink — hides foreground pixels during active blink phase |
| `[14]` | `CS` | Column Separator — draws dotted vertical tick at `sub_x == 0`, glyph row 14 |
| `[15]` | `ND` | Non-Display — forces foreground pixels off (password fields) |

### 4.4 Color Palettes (`palette_sel[1:0]`)

| Index | `2'd0`: 3179/3488 7-Color | `2'd1`: 5251 Green (P39) | `2'd2`: Amber Phosphor | `2'd3`: Mono White |
| :---: | :--- | :--- | :--- | :--- |
| `0` Green | `#20E840` | `#24F050` | `#FFB020` | `#E8ECE8` |
| `1` White | `#F0F4F0` | `#A0FFA8` | `#FFD878` | `#FFFFFF` |
| `2` Red | `#FF3838` | `#32FF60` | `#FFC440` | `#FFFFFF` |
| `3` Turquoise | `#28F0F0` | `#24F050` | `#FFB020` | `#D8E0D8` |
| `4` Yellow | `#FFE830` | `#74FF88` | `#FFCC58` | `#FFFFFF` |
| `5` Pink | `#FF58C8` | `#32FF60` | `#FFB838` | `#E0E0E0` |
| `6` Blue | `#4890FF` | `#18C840` | `#D88C14` | `#B8C0B8` |
| `7` Black | `#000000` | `#000000` | `#000000` | `#000000` |

### 4.5 Overlay Features & Planned SoC Register Map

Implemented in M0 (`pano5250_display.v`):
- **Hardware cursor**: Block (full `sub_y` cell invert) or underline (glyph rows 13–15), steady or blinking.
- **OIA separator rule line**: 2-pixel horizontal separator drawn at the top of row 24 (`25×80`) or row 27 (`28×132`).
- **Split-screen divider**: 2-pixel horizontal bar drawn at the top of `split_row` when `split_en = 1`.
- **CRT scanline dimming**: Halves RGB brightness (`>> 1`) on odd doubled vertical scanlines (`sub_y[0] == 1`) when `scanline_en = 1`.
- **Hardware blink phase**: Toggles every 16 frames (~1.875 Hz at 60 Hz) from `frame_tick`.

Planned SoC MMIO register map (per head, M2+):

| Offset | Name | Description |
| :---: | :--- | :--- |
| `0x0000` | `CTRL` | `mode_timing`, `mode_132`, `palette_sel`, `scanline_en`, `oia_rule_en`, `split_en`, `cursor_en`, `cursor_block`, `cursor_blink`, `crosshair_en` |
| `0x0004` | `CURSOR` | `{cursor_col[7:0], cursor_row[4:0]}` |
| `0x0008` | `SPLIT` | `split_row[4:0]`, session B offset (optional future windowing) |
| `0x000C` | `STATUS` | `frame_cnt`, `blink_phase`, `vblank` |
| `0x2000`–`0x3FFF` | `CELL_RAM` | 4096 × 16-bit character + attribute buffer |

On G2 boards, two independent `pano5250_display` instances can drive `DVI0` and `DVI1` concurrently for 3488-style dual-head sessions.

---

## 5. Font ROM (`tools/gen_font_rom.py`)

A clean-room Python 3 stdlib script generates `build/font_8x16.hex` (4096 entries, MSB = leftmost pixel):
- `0x20`–`0x7E`: Complete printable ASCII set with slashed zero and clear `1`/`l`/`I` differentiation.
- `0x80`–`0x9F`: Single and double box-drawing characters, corners, T-junctions, scrollbar arrows, and shade/solid blocks for ENPTUI windows and 3488 setup frames.
- `0xA0`–`0xBF`: Operator Information Area (OIA) status glyphs (system available, input inhibited `X`, insert `^`, shift, message waiting, printer active, TLS lock).
- `0xC0`–`0xFF`: Common Latin-1 / European accented characters (`£`, `€`, `¢`, `¬`, `§`, `Ä`, `Ö`, `Ü`, `ß`, `é`, `è`, `ç`, `ñ`, `à`, etc.) used by `CP285`, `CP273`, `CP297`, `CP500`, `CP1140`, and `CP1148`.

---

## 6. Protocol & Firmware Architecture (Planned M3–M9)

### 6.1 Terminal Models & Data Stream
- Supported device types: `IBM-5251-11`, `IBM-3179-2`, `IBM-3477-FC`, `IBM-3488` (4–8 concurrent sessions; jump keys, split-screen, and dual-head on G2).
- 5250 data stream parser covering WTD, Clear Unit, Clear Unit Alternate, Clear Format Table, Read MDT Fields, Read Screen, Write Structured Field (Query Reply), and ENPTUI (windows, scrollbars, pushbuttons, selection fields) with USB mouse hotspot click positioning.
- Selectable SBCS EBCDIC codepages: `CP037` (US), `CP1140` (US Euro), `CP500` (International), `CP285` (UK), `CP273` (Germany), `CP297` (France), `CP1148` (International Euro).

### 6.2 TN5250 / TN5250E / TN5250S
- RFC 1205 (5250 Telnet), RFC 2877 (TN5250E device naming, printer association, environment variables), and RFC 4777 (TN5250E extensions).
- **TN5250S**: TLS over TCP port 992 using a permissive TLS library (BearSSL/mbedTLS) with optional RTL AES-GCM/SHA-256 acceleration on G2/DZ22.

### 6.3 SNA Remote Workstation Controller (IBM 5394/5494-style)
Both Layer-2 transports share a single **IEEE 802.2 LLC2** state machine (`SABME`, `UA`, `DM`, `DISC`, `FRMR`, `I`, `RR`, `RNR`, `REJ`, `T1`/`T2`/`Ti` timers, `N2` retry, sequence window `k=7`/`127`):

1. **DLSw v1 / v2** (RFC 1795 / RFC 2166): TCP ports `2065`/`2067` (and UDP `2067` explorer/reachability) interoperating with Cisco IOS DLSw+ or software DLSw peers.
2. **Direct raw IEEE 802.2 LLC2 over Ethernet**: Direct Layer-2 frames with configurable local/remote MAC and SAP (default `0x04`) for same-LAN AS/400 connections without a DLSw router.

Above LLC2:
- **FID2 TH / RH / RU** framing.
- **PU 2.0** (XID Format 0, 5394-style) and **PU 2.1** (XID Format 3, 5494-style), selectable per profile.
- Per-profile parameters: `IDBLK` (12-bit), `IDNUM` (20-bit), CP name, local/remote MAC, local/remote SAP, Max BTU size (`521`/`1033`/`2057`), and both active outbound (`XID`/`SABME`) and host-initiated passive responder modes.
- **LU Type 7**: 5250 interactive display sessions.
- **LU Type 1 / LU Type 4**: SCS printer sessions routed directly over **LPR (RFC 1179, TCP port 515)** or **raw TCP port 9100**. (TN5250E `IBM-3812-1` printer sessions share the same spool output path; no FAT32 VFS is used.)

### 6.4 Keyboards, Audio, and Setup Mode
- **USB HID keyboards**: PC 104-key mappings and 122-key IBM terminal keyboard mappings (compatible with `pico-hid`, QMK, and Soarer converter layouts), plus HID mouse for cursor positioning and ENPTUI clicks.
- **Audio**: WM8750 I2S codec generating the 5250 alarm bell and optional IBM keyclick.
- **Setup Mode & Persistence**: IBM 3488 style text-mode setup screens rendered via the RTL display engine; configuration persisted in SPI flash with a `PTCF`-compatible header.

---

## 7. Resource Budget Estimates

| Subsystem | G2 LX150 (268 BRAM / 92K LUT6) | G2C LX100 (172 BRAM / 63K LUT6) | G1 3S1600E (36 BRAM / ~14.7K LUT4) |
| :--- | :---: | :---: | :---: |
| RTL 5250 Display Engine (1 head) | ~6 BRAM, ~400 LUT | ~6 BRAM, ~400 LUT | ~6 BRAM, ~600 LUT |
| RTL 5250 Display Engine (2nd head) | ~6 BRAM, ~400 LUT | ~6 BRAM, ~400 LUT | Omitted (VGA only) |
| Hazard3 RV32IMC + I/D Cache + SRAM | ~16 BRAM, ~3.5K LUT | ~16 BRAM, ~3.5K LUT | ~12 BRAM, ~3.5K LUT |
| DDR2/LPDDR + Arbiter | ~2 BRAM, ~1.5K LUT | ~2 BRAM, ~1.5K LUT | ~1 BRAM, ~1.2K LUT |
| Ethernet MAC + USB Host + Audio | ~6 BRAM, ~3.0K LUT | ~6 BRAM, ~3.0K LUT | ~4 BRAM, ~2.8K LUT |
| Optional AES-GCM / SHA-256 | ~4 BRAM, ~2.5K LUT | ~4 BRAM, ~2.5K LUT | Omitted / SW-only |
| **Estimated Total** | **~40 BRAM (15%)** | **~40 BRAM (23%)** | **~23 BRAM (64%)** |

Exact M0 Yosys utilization numbers are printed by `make synth-check`.
