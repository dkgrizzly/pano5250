# Pano5250 Milestones

This document defines the phased bring-up plan from M0 (RTL display engine scaffold) through M10 (G1 port and release hardening).

| Milestone | Title | Target Boards | Status | Verification |
| :---: | :--- | :--- | :--- | :--- |
| **M0** | Repository Scaffold, Constraints & RTL 5250 Display Engine | All (sim + synth) | Complete (Sim & Synth) | `tb_pano5250_m0`: 22/22 PASS; `xc6s` 6 BRAM / 337 LUT; `xc3s` 6 BRAM / 435 LUT4 |
| **M1** | Clean-Room RV32IM SoC, UART/SPI/Timer & Boot Firmware | G2 Rev A/B | Complete (Sim; HW Pending) | `tb_pano5250_m1`: 4/4 PASS (1656 cycles); `fw_m1.hex` 167 words |
| **M2** | Dual-Head Display CSRs, Audio Tone & 3488 Setup UI | G2 Rev A/B, G2C, DZ22-2 | Complete (Sim & Host; HW Pending) | `tb_pano5250_m2`: 4/4 PASS; `test_m2_setup_ui`: PASS; RV32IM OK |
| **M3** | USB Bridge, HID (104/122-key, Mouse) & EBCDIC Codepages | G2 Rev A/B | Complete (Host; HW Pending) | `test_m3_input_ebcdic`: PASS (7 codepages); RV32IM OK |
| **M4** | Ethernet MAC (IPv4 + Raw L2), TCP/IPv4 & `PTCF` Config | G2 Rev A/B | Complete (Sim & Host; HW Pending) | `tb_pano5250_m4_eth`: 5/5 PASS; `test_m4_net_ptcf`: PASS; RV32IM OK |
| **M5** | 5250 Data Stream Engine, Multi-Session & ENPTUI | G2 Rev A/B | Complete (Host; HW Pending) | `test_m5_ds5250`: PASS; RV32IM OK |
| **M6** | TN5250 / TN5250E / `IBM-3812-1` Printing (LPR / TCP 9100) | G2 Rev A/B | Complete (Host; HW Pending) | `test_m6_tn5250_print`: PASS; RV32IM OK |
| **M7** | AES-128 / SHA-256 RTL & TN5250S (TLS 1.2 / GCM) | G2 Rev A/B, G2C, DZ22-2 | Complete (Sim & Host; HW Pending) | `tb_pano5250_m7_crypto`: 3/3 NIST PASS; `test_m7_tls`: PASS; RV32IM OK |
| **M8** | Shared IEEE 802.2 LLC2 Engine, DLSw v1/v2 & Raw L2 Ethernet | G2 Rev A/B | Complete (Host; HW Pending) | `test_m8_llc2_dlsw`: PASS (incl. `REJ(2)` recovery); RV32IM OK |
| **M9** | SNA PU 2.0/2.1 (5394/5494) + LU 7 Display + LU 1/4 SCS Print | G2 Rev A/B, G2C, DZ22-2 | Complete (Host; HW Pending) | `test_m9_sna`: PASS (DLSw PU2.0/2.1 + Raw LLC2 PU2.1); RV32IM OK |
| **M10** | G2/G2C/DZ22-2 & G1 Wrappers, Monolithic FW & Synthesis | All | Complete (Synth & Lint; HW Pending) | `fw_g2.bin` 33 KB; `fw_g1.bin` 33 KB; `xc6s` 22 BRAM / 9,164 LUT; `xc3s` 12 BRAM / 5,172 LUT4 |

---

## Detailed Deliverables & Pass Criteria

### M0 — Repository Scaffold, Constraints & RTL 5250 Display Engine
- **Deliverables**:
  - Clean-room MIT license, `.gitignore`, strictly ASD-STE100 compliant `README.md`, `docs/ARCHITECTURE.md`, `docs/MILESTONES.md`.
  - Clean-room `constraints/pano_g2.ucf` and `constraints/pano_g1.ucf`.
  - `tools/gen_font_rom.py` generating `build/font_8x16.hex` (ASCII, box-drawing/ENPTUI, OIA icons, Latin-1 accents).
  - `rtl/video/pano5250_timing.v`, `rtl/video/pano5250_font_rom.v`, `rtl/video/pano5250_display.v`, `rtl/top/pano5250_m0_top.v`.
  - Self-checking Icarus Verilog testbench `sim/tb_pano5250_m0.v` and `Makefile`.
- **Pass Criteria**:
  - `make font` writes 4096 valid hex bytes to `build/font_8x16.hex`.
  - `make test-m0` passes timing (`1280×1024` & `1680×1050`), `25×80` & `28×132` rendering, all attributes (`RI`, `UL`, `BL`, `CS`, `ND`), palettes, cursor, OIA rule line, CRT scanlines, and M0 boot banner checks with 0 failures.
  - `make lint` completes cleanly under `verilator --lint-only -Wall`.
  - `make synth-check` infers `RAMB16*` for cell RAM and font ROM on both `xc6s` and `xc3s` with comfortable G1 resource headroom.

### M1 — Hazard3 RV32IMC SoC, Memory Controller & SPI Flash Boot
- **Deliverables**: Clean-room integration of permissive-licensed Hazard3 RV32IMC, scratchpad SRAM, DDR2 controller, UART, timer, and SPI flash boot/config reader (`PTCF`).
- **Pass Criteria**: RV32IMC firmware boots on G2 Rev A/B hardware, passes DDR2 pattern test, and reads/writes `PTCF` configuration in SPI flash.

### M2 — Live G2 Video Bring-Up (`DVI0` + `DVI1`), Audio & 3488 Setup Shell
- **Deliverables**: CH7301C I2C init, pixel clock PLLs (`108.0 MHz` / `146.25 MHz`), dual-head MMIO wiring to `pano5250_display`, WM8750 alarm bell/keyclick driver, and IBM 3488 text-mode setup menu skeleton.
- **Pass Criteria**: Crisp `1280×1024@60Hz` output on G2 `DVI0`/`DVI1` and `1680×1050@60Hz` on DZ22-2 LCD; audible bell and keyclick.

### M3 — USB Host HID (104-key, 122-key, Mouse) & EBCDIC Codepages
- **Deliverables**: USB3300 ULPI host controller + USB2514 hub enumeration, PC 104-key and IBM 122-key terminal HID keymaps (`pico-hid`/QMK/Soarer compatible), USB mouse cursor positioning, and SBCS EBCDIC tables (`CP037`/`1140`/`500`/`285`/`273`/`297`/`1148`).
- **Pass Criteria**: Host unit tests and live G2 keyboard input produce exact AID keys, field navigation, and codepage glyph mapping.

### M4 — Ethernet MAC, Bare-Metal TCP/IPv4 & `PTCF` Config Storage
- **Deliverables**: Marvell 88E1119R GMII MAC with simultaneous IPv4/ARP/DHCP/DNS/TCP stack and raw Layer-2 EtherType/802.2 SAP receive/transmit hook.
- **Pass Criteria**: DHCP lease, ping, outbound TCP connection, and raw L2 frame loopback succeed on live G2 hardware.

### M5 — 5250 Data Stream Engine, Multi-Session & ENPTUI
- **Deliverables**: Full 5250 command/order parser, format table, MDT/AID handling, 4–8 concurrent session switcher, hardware split-screen (`split_row`), dual-head assignment, and ENPTUI windows/scrollbars/pushbuttons.
- **Pass Criteria**: Unit test suite passes scripted IBM 5250 sign-on, subfile, error-line, Query Reply, and ENPTUI window fixtures.

### M6 — TN5250 / TN5250E / `IBM-3812-1` Printing
- **Deliverables**: RFC 1205/2877/4777 client, device-name negotiation, `IBM-3812-1` SCS printer session forwarding to LPR (RFC 1179, TCP 515) and raw TCP port 9100.
- **Pass Criteria**: Interactive sign-on, `27×132` screen, and print spool delivery succeed against a real IBM AS/400 or IBM i host.

### M7 — TN5250S (TLS Port 992) & Optional Crypto Acceleration
- **Deliverables**: Permissive-licensed TLS stack (BearSSL/mbedTLS), CA/fingerprint verification, and optional RTL AES-GCM/SHA-256 accelerator on G2/DZ22.
- **Pass Criteria**: Encrypted TN5250S session connects on port 992 to an IBM i host with acceptable handshake latency.

### M8 — Shared IEEE 802.2 LLC2 Engine, DLSw v1/v2 & Raw L2 Ethernet
- **Deliverables**: Single LLC2 state machine (`SABME`/`UA`/`DM`/`DISC`/`I`/`RR`/`RNR`/`REJ` + timers), DLSw v1/v2 TCP `2065`/`2067` + UDP `2067` framing, and direct raw IEEE 802.2 Ethernet framing.
- **Pass Criteria**: Host tests and live capture confirm clean LLC2 link establishment against both Cisco IOS DLSw+ and same-LAN Ethernet peer.

### M9 — SNA PU 2.0/2.1 (5394/5494) + LU 7 Display + LU 1/4 SCS Print
- **Deliverables**: FID2 TH/RH/RU framing, configurable PU 2.0 (XID Format 0) and PU 2.1 (XID Format 3), `IDBLK`/`IDNUM`/MAC/SAP/Max-BTU profiles, active and passive XID/SABME handling, LU 7 5250 display, and LU 1/4 SCS print to LPR/TCP 9100.
- **Pass Criteria**: Controller attaches to a real IBM AS/400 or IBM i host as a remote workstation controller over both DLSw and direct LLC2.

### M10 — Pano Logic G1 (`XC3S1600E`) Trimmed Port & Release Hardening
- **Deliverables**: G1-specific top-level with THS8135 VGA + ICS307 clock + KSZ8721BL MII + ISP1760BE USB + LPDDR, trimmed profile (single-head VGA, 4 sessions, SW-only or disabled TLS) as required to fit 36 BRAMs / ~14.7K LUT4s.
- **Pass Criteria**: Timing closure on `XC3S1600E-5FGG320C`, live VGA TN5250E and SNA verification, and clean release documentation.
