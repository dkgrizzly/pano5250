# Pano5250

Pano5250 is a clean-room terminal simulator for Pano Logic FPGA zero clients. It acts as an IBM 5250, IBM 3179, and IBM 3488 terminal. The project uses the MIT license and contains no GPL source code.

## Project Status

Milestone M0 is complete. The repository holds the M0 RTL display engine, the font ROM script, the testbench, and the pin constraint files. Later milestones add the Hazard3 SoC, USB host logic, network stack, TN5250E, SNA, and DLSw firmware.

## Target Hardware

Pano5250 targets four FPGA boards in this order:

1. **Pano Logic G2 Rev A and Rev B**: `XC6SLX150-2FGG484`, 128 MB DDR2, dual DVI outputs, and 16 MB SPI flash.
2. **Pano Logic G2 Rev C**: `XC6SLX100-2FGG484` FPGA with the same G2 pin layout.
3. **Fujitsu DZ22-2**: `XC6SLX150-2FGG484` FPGA inside a 1680 by 1050 LCD monitor with stereo speakers.
4. **Pano Logic G1**: `XC3S1600E-5FGG320C` FPGA, 32 MB LPDDR memory, one VGA output, and 1 MB SPI flash.

The Pano Logic G1 profile can omit dual-head video, hardware TLS, and sessions five through eight if FPGA resources are low.

## Network Protocols

Pano5250 makes outbound connections to IBM AS/400 and IBM i host systems with these protocols:

- **TN5250 and TN5250E**: RFC 1205, RFC 2877, and RFC 4777 sessions over TCP.
- **TN5250S**: Encrypted TN5250E sessions over TLS on TCP port 992.
- **SNA remote workstation controller**: IBM 5394 and IBM 5494 style PU 2.0 and PU 2.1 controller logic.
- **SNA logical units**: LU Type 7 for displays, and LU Type 1 or LU Type 4 for SCS printers.
- **DLSw version 1 and version 2**: RFC 1795 and RFC 2166 tunnels to Cisco IOS DLSw+ or software DLSw peers.
- **Direct IEEE 802.2 LLC2**: Raw Layer 2 Ethernet frames for same-LAN IBM AS/400 connections without a DLSw router.

You can set XID Format 0 or XID Format 3, `IDBLK`, `IDNUM`, MAC addresses, SAP values, and maximum BTU size for each profile. The controller accepts both outbound and host-initiated XID and SABME sequences.

## Main Functions

- **Dedicated RTL display engine**: Hardware logic draws 25 by 80 and 28 by 132 text grids directly to video output.
- **Fixed monitor timing**: 1280 by 1024 at 60 Hz for G2 and G1 boards, and 1680 by 1050 at 60 Hz for DZ22-2.
- **Display palettes**: IBM 5251 green phosphor, amber phosphor, IBM 3179 and 3488 seven-color mode, and high-contrast white.
- **Cell attributes**: Reverse image, underline, blink, column separator, non-display, hardware cursor, OIA rule line, and CRT scanline dimming.
- **Multiple sessions**: Four to eight sessions with jump keys, hardware split-screen mode, and dual-head output on G2 boards.
- **Enhanced 5250**: ENPTUI windows, scrollbars, pushbuttons, selection fields, and USB mouse cursor movement.
- **EBCDIC codepages**: `CP037`, `CP1140`, `CP500`, `CP285`, `CP273`, `CP297`, and `CP1148`.
- **Keyboards**: PC 104-key USB HID keyboards and 122-key IBM terminal USB keyboards.
- **Printers**: `IBM-3812-1` and SCS output to network LPR (TCP port 515) or raw TCP port 9100.
- **Audio**: Alarm bell and IBM keyclick sounds through the WM8750 audio codec.
- **Setup screen**: IBM 3488 style text menus that save configuration data in SPI flash.

## Directory Structure

| Path | Contents |
| :--- | :--- |
| `constraints/pano_g2.ucf` | Clean-room pin constraints for G2 Rev A, G2 Rev B, G2 Rev C, and DZ22-2 |
| `constraints/pano_g1.ucf` | Clean-room pin constraints for Pano Logic G1 |
| `docs/ARCHITECTURE.md` | Full hardware, display engine, protocol, and resource specification |
| `docs/MILESTONES.md` | Milestone list from M0 to M10 with pass criteria |
| `rtl/video/` | RTL timing generator, font ROM wrapper, and 5250 display engine |
| `rtl/top/` | M0 top-level module with a self-test banner state machine |
| `sim/` | Self-checking Icarus Verilog testbench for milestone M0 |
| `tools/` | Clean-room Python script that makes the 8 by 16 font ROM file |
| `Makefile` | Commands for font output, simulation, lint, and synthesis checks |
| `LICENSE` | MIT license text |

## Prerequisites

Install these tools on your Linux workstation before you start the checks:

- `python3`
- `iverilog` and `vvp`
- `verilator`
- `yosys`
- GNU `make`

Later hardware bitstream targets also need Xilinx ISE 14.7 and `riscv64-unknown-elf-gcc`.

## M0 Check Procedure

Do these commands from the project root directory to check milestone M0:

1. Make the 8 by 16 font ROM hex file:

   ```sh
   make font
   ```

2. Start the self-checking M0 simulation:

   ```sh
   make test-m0
   ```

3. Do the Verilator lint check on all RTL files:

   ```sh
   make lint
   ```

4. Do the Yosys synthesis checks for Spartan-6 and Spartan-3E targets:

   ```sh
   make synth-check
   ```

5. Delete all temporary output files when necessary:

   ```sh
   make clean
   ```

Each command must exit with code 0. The simulation log must show zero failures.

## Documentation

- [ARCHITECTURE.md](docs/ARCHITECTURE.md) gives the technical design in standard engineering English.
- [MILESTONES.md](docs/MILESTONES.md) gives the development plan and test criteria.
- [LICENSE](LICENSE) gives the MIT license terms.

## Technical Names

This README uses these Technical Names in agreement with ASD-STE100 rules:

- `terminal simulator`, `zero client`, `display engine`, `font ROM`, `cell attribute`, `OIA rule line`, `split-screen`, `dual-head`
- `scanline dimming`, `codepage`, `clean-room`, `pin constraints`, `testbench`, `lint check`, `synthesis check`
- `BTU`, `DLSw`, `EBCDIC`, `ENPTUI`, `FPGA`, `HID`, `LLC2`, `LPR`, `LU`, `MAC`, `PU`, `RTL`, `SABME`, `SAP`, `SCS`, `SNA`, `SoC`, `SPI`, `TCP`, `TLS`, `TN5250`, `TN5250E`, `TN5250S`, `USB`, `XID`
