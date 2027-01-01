# Pano5250

Pano5250 is a clean-room terminal simulator for Pano Logic FPGA zero clients. It acts as an IBM 5250, IBM 3179, and IBM 3488 terminal. The project uses the MIT license and contains no GPL source code.

## Project Status

Milestones M0 through M10 are complete in simulation and host tests. Hardware bring-up on Pano Logic G2 Rev B passed for dual DVI, Gigabit Ethernet, TN5250, and USB HID. Hardware bring-up on Pano Logic G1 passed for single-head VGA (primary 1440 by 800 at 60 Hz with 720 by 400 at 70 Hz, 1280 by 960 at 60 Hz, and 640 by 480 at 60 Hz fallbacks; automatic 1280 by 960 switching for 27 by 132 sessions; press `V` in the `SETUP MODE` main menu to cycle modes), MII Ethernet, DHCP with Option 224 (`panos38=<host>:<port>`) and UDP session broker fallback, UART input, POST screen, setup mode, and USB keyboard and mouse HID. Live interoperability with Pano S/38 (`10.25.50.111`) passed for TN5250E `IBM-3179-2` `QCONSOLE` (TCP port 2323) and UDP auto-provisioning broker sessions (UDP port 5250) with accurate field cursor placement, lengthless `SF` field support, Caps Lock handling, a true TCP receive window, and a 2 KB GDS record buffer (`NET_TCP_RX_BUF=1536`, `TN5250_RX_RECORD_SIZE=2048`). Right-Ctrl acts as the IBM PC122 Reset key on USB keyboards. The G1 build uses all 36 of 36 BRAMs (56 KB SRAM, 4 KB read-only data ROM, display buffers, font ROM, and Ethernet buffers) and removes all BRAM and CLB `PROHIBIT` constraints (`ag_soc` area group plus `tools/g1_route_patch.py`). G1 USB support uses the NXP ISP1760BE and SMSC USB2513 hardware with Boot and Report protocol devices. The G1 mouse pointer is separate from the 5250 text cursor. It shows on movement, hides after typing or idle time, and moves the text cursor only on click. At boot, the G1 firmware shows a 5-second POST screen with a centered `pano` logo, license text, energy notice, horizontal rule, and blank OIA. Normal operation uses the IBM 3488 InfoWindow II OIA layout with debug OIA off by default. Each G1 session sends a 1-byte RFC 1122 TCP keepalive every 15 seconds when idle (5-second ACK timeout), detects Ethernet link loss, retries once after a drop, and then shows the InfoWindow II communication-check indicator with the keyboard locked until Reset or session selection. Press `Alt+S` on USB, `Ctrl+S` or `F12` on UART, or the front button to toggle `SETUP MODE`. The repository contains the RTL SoC, dual-head display engine, ULPI USB host, ISP1760BE bridge, crypto cores, and RV32IM firmware.

## Target Hardware

Pano5250 targets four FPGA boards in this order:

1. **Pano Logic G2 Rev A and Rev B**: `XC6SLX150-2FGG484`, 128 MB DDR2, dual DVI outputs, and 16 MB SPI flash.
2. **Pano Logic G2 Rev C**: `XC6SLX100-2FGG484` FPGA with the same G2 pin layout.
3. **Fujitsu DZ22-2**: `XC6SLX150-2FGG484` FPGA inside a 1680 by 1050 LCD monitor with stereo speakers.
4. **Pano Logic G1**: `XC3S1600E-5FGG320C` FPGA, 32 MB LPDDR memory, one VGA output, and 1 MB SPI flash.

The Pano Logic G1 profile omits dual-head video, hardware crypto cores, and sessions five through eight.

## Network Protocols

Pano5250 makes outbound connections to IBM AS/400 and IBM i host systems with these protocols:

- **TN5250 and TN5250E**: RFC 1205, RFC 2877, and RFC 4777 sessions over TCP.
- **TN5250S**: Encrypted TN5250E sessions over TLS 1.2 on TCP port 992.
- **SNA remote workstation controller**: IBM 5394 and IBM 5494 style PU 2.0 and PU 2.1 controller logic.
- **SNA logical units**: LU Type 7 for displays, and LU Type 1 or LU Type 4 for SCS printers.
- **DLSw version 1 and version 2**: RFC 1795 and RFC 2166 tunnels to Cisco IOS DLSw+ or software DLSw peers.
- **Direct IEEE 802.2 LLC2**: Raw Layer 2 Ethernet frames for same-LAN IBM AS/400 connections without a DLSw router.

You can set XID Format 0 or XID Format 3, `IDBLK`, `IDNUM`, MAC addresses, SAP values, and maximum BTU size for each profile. The controller accepts both outbound and host-initiated XID and SABME sequences.

## Main Functions

- **Dedicated RTL display engine**: Hardware logic draws 25 by 80 and 28 by 132 text grids directly to video output.
- **Clean-room RV32IM SoC**: A multi-cycle processor connects SRAM, UART, SPI, timer, audio, USB, Ethernet, crypto, and display blocks.
- **Monitor timing**: 1280 by 1024 at 60 Hz for G2 boards, 1440 by 800 at 60 Hz primary (with 720 by 400 at 70 Hz, 1280 by 960 at 60 Hz, and 640 by 480 at 60 Hz fallbacks) for G1 boards, and 1680 by 1050 at 60 Hz for DZ22-2.
- **Display palettes**: IBM 5251 green phosphor, amber phosphor, IBM 3179 and 3488 seven-color mode, and high-contrast white.
- **Cell attributes**: Reverse image, underline, blink, column separator, non-display, hardware cursor, OIA rule line, and CRT scanline dimming.
- **Multiple sessions**: Four to eight sessions with jump keys, hardware split-screen mode, and dual-head output on G2 boards.
- **Enhanced 5250**: ENPTUI windows, scrollbars, pushbuttons, selection fields, and USB mouse cursor movement.
- **EBCDIC codepages**: `CP037`, `CP1140`, `CP500`, `CP285`, `CP273`, `CP297`, and `CP1148`.
- **Keyboards**: PC 104-key USB HID keyboards and 122-key IBM terminal USB keyboards.
- **Printers**: `IBM-3812-1` and SCS output to network LPR (TCP port 515) or raw TCP port 9100.
- **Audio**: Alarm bell and IBM keyclick sounds through the WM8750 audio codec.
- **Setup screen**: `SETUP MODE` text menus that apply display settings live, edit TN5250 host IP and port, show live IP address, netmask, gateway, and DNS server (editable in `STATIC` mode), toggle debug OIA, and save configuration data in SPI flash.
- **Auto provisioning**: Supports DHCP Option 224 (`panos38=<host>:<port>`) and the UDP 5250 session broker, with flash session settings as fallback.
- **Character generator font**: Uses `~/5291_U9_7362987_2732.bin` automatically when present on the build host, or the built-in clean-room font otherwise. Pass `FONT_ROM_5291=none` to `make` to force the clean-room font. The ROM file is ignored by Git and is never committed.

## Directory Structure

| Path | Contents |
| :--- | :--- |
| `constraints/` | Clean-room pin constraints for G2 Rev A, G2 Rev B, G2 Rev C, DZ22-2, and G1 |
| `docs/ARCHITECTURE.md` | Full hardware, SoC, display engine, protocol, and resource specification |
| `docs/MILESTONES.md` | Milestone list from M0 to M10 with measured test and synthesis results |
| `rtl/cpu/` | Clean-room multi-cycle RV32IM processor core |
| `rtl/video/` | RTL timing generator, font ROM wrapper, and 5250 display engine |
| `rtl/periph/` | UART, SPI master, cycle timer, GPIO, and USB bridge modules |
| `rtl/audio/` | WM8750 I2S tone generator and I2C register block |
| `rtl/net/` | Ethernet MAC with IEEE 802.3 CRC-32 and raw IEEE 802.2 frame access |
| `rtl/crypto/` | Iterative AES-128 and SHA-256 hardware cores with MMIO wrapper |
| `rtl/soc/` | Parameterized SoC top module for single-head and dual-head boards |
| `rtl/top/` | M0 test top, G2 and DZ22-2 wrapper, and trimmed G1 wrapper |
| `rtl/boards/` | Clean-room board clock, pad, and ICS307 synthesizer wrappers for G1 and G2 |
| `fw/` | Monolithic RV32IM firmware for setup UI, 5250, TN5250E, TLS, LLC2, DLSw, and SNA |
| `sim/` | Self-checking Icarus Verilog testbenches for M0, M1, M2, M4, and M7 |
| `tests/` | Host C unit and integration tests for M2 through M9 |
| `tools/` | Clean-room Python scripts for font ROM and binary hex output |
| `Makefile` | Commands for firmware, simulation, host tests, lint, and synthesis checks |
| `LICENSE` | MIT license text |

## Prerequisites

Install these tools on your Linux workstation before you start the checks:

- `python3`
- `gcc`
- `riscv64-unknown-elf-gcc` and `riscv64-unknown-elf-objcopy`
- `iverilog` and `vvp`
- `verilator`
- `yosys`
- GNU `make`

Later hardware bitstream targets also need Xilinx ISE 14.7.

## Full Check Procedure

Do these commands from the project root directory to check milestones M0 through M10:

1. Compile the monolithic RV32IM firmware for G2 and G1 boards:

   ```sh
   make fw-g2 fw-g1
   ```

2. Start all RTL simulations and host C tests:

   ```sh
   make test-all
   ```

3. Do the Verilator lint check on all RTL top modules:

   ```sh
   make lint
   ```

4. Do the Yosys synthesis checks for G2 and G1 top modules:

   ```sh
   make synth-check
   ```

5. Delete all temporary output files when necessary:

   ```sh
   make clean
   ```

Each command must exit with code 0. Every test log must show zero failures.

## Documentation

- [ARCHITECTURE.md](docs/ARCHITECTURE.md) gives the technical design in standard engineering English.
- [MILESTONES.md](docs/MILESTONES.md) gives the development plan and measured verification results.
- [LICENSE](LICENSE) gives the MIT license terms.

## Technical Names

This README uses these Technical Names in agreement with ASD-STE100 rules:

- `terminal simulator`, `zero client`, `display engine`, `font ROM`, `cell attribute`, `OIA rule line`, `split-screen`, `dual-head`, `POST screen`
- `scanline dimming`, `codepage`, `clean-room`, `pin constraints`, `testbench`, `lint check`, `synthesis check`, `bitstream`, `single-head`
- `AES-128`, `BTU`, `CRC-32`, `DHCP`, `DLSw`, `DNS`, `EBCDIC`, `ENPTUI`, `FPGA`, `GPIO`, `HID`, `I2C`, `I2S`, `ICS307`, `LLC2`, `LPR`, `LU`, `MAC`, `MII`, `MMIO`, `OIA`, `PU`, `ROM`, `RTL`, `RV32IM`, `SABME`, `SAP`, `SCS`, `SHA-256`, `SNA`, `SoC`, `SPI`, `SRAM`, `TCP`, `TLS`, `TN5250`, `TN5250E`, `TN5250S`, `UART`, `UDP`, `USB`, `VGA`, `XID`
