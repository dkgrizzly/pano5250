# SPDX-License-Identifier: MIT
# Pano5250 — Top-level Makefile (M0: Font ROM, Sim, Lint, Yosys Synth Checks)

SHELL     := /bin/bash
PYTHON    ?= python3
IVERILOG  ?= iverilog
VVP       ?= vvp
VERILATOR ?= verilator
YOSYS     ?= yosys
RV_GCC    ?= riscv64-unknown-elf-gcc
RV_OBJCPY ?= riscv64-unknown-elf-objcopy
HOST_CC   ?= gcc

BUILD_DIR := build
FONT_HEX  := $(BUILD_DIR)/font_8x16.hex
FW_M1_HEX := $(BUILD_DIR)/fw_m1.hex

VIDEO_RTL := \
	rtl/video/pano5250_timing.v \
	rtl/video/pano5250_font_rom.v \
	rtl/video/pano5250_display.v

SOC_RTL := \
	$(VIDEO_RTL) \
	rtl/cpu/pano5250_rv32im.v \
	rtl/periph/pano5250_uart.v \
	rtl/periph/pano5250_spi.v \
	rtl/periph/pano5250_timer.v \
	rtl/audio/pano5250_audio.v \
	rtl/net/pano5250_eth_mac.v \
	rtl/crypto/pano5250_aes128.v \
	rtl/crypto/pano5250_sha256.v \
	rtl/crypto/pano5250_crypto_mmio.v \
	rtl/periph/pano5250_usb_bridge.v \
	rtl/soc/pano5250_soc.v

TOP_RTL := \
	$(VIDEO_RTL) \
	rtl/top/pano5250_m0_top.v

.PHONY: help dirs font fw-m1 test-m0 test-m1 lint synth-g2 synth-g1 synth-check clean

help:
	@echo "Pano5250 Makefile targets:"
	@echo "  font         Generate build/font_8x16.hex (256 glyphs x 16 rows)"
	@echo "  fw-m1        Compile bare-metal RV32IM M1 self-test firmware"
	@echo "  test-m0      Run self-checking Icarus Verilog M0 testbench"
	@echo "  test-m1      Run self-checking Icarus Verilog M1 SoC testbench"
	@echo "  lint         Run Verilator --lint-only -Wall across all RTL"
	@echo "  synth-g2     Yosys xc6s synthesis check (G2 / G2C / DZ22-2)"
	@echo "  synth-g1     Yosys xc3s synthesis check (G1 XC3S1600E)"
	@echo "  synth-check  Run both synth-g2 and synth-g1"
	@echo "  clean        Remove build outputs"

dirs:
	@mkdir -p $(BUILD_DIR)

font: dirs
	$(PYTHON) tools/gen_font_rom.py -o $(FONT_HEX)

fw-m1: dirs
	$(RV_GCC) -march=rv32im -mabi=ilp32 -Os -Wall -Wextra -Werror -ffreestanding -nostdlib \
		-Ifw/include -T fw/boot/link.ld fw/boot/start.S fw/boot/m1_selftest.c -o $(BUILD_DIR)/fw_m1.elf
	$(RV_OBJCPY) -O binary $(BUILD_DIR)/fw_m1.elf $(BUILD_DIR)/fw_m1.bin
	$(PYTHON) tools/bin2hex32.py $(BUILD_DIR)/fw_m1.bin -o $(FW_M1_HEX) --words 4096

test-m0: font
	$(IVERILOG) -g2001 -Wall -o $(BUILD_DIR)/tb_pano5250_m0.vvp $(TOP_RTL) sim/tb_pano5250_m0.v
	$(VVP) $(BUILD_DIR)/tb_pano5250_m0.vvp

test-m9: dirs
	$(HOST_CC) -Wall -Wextra -Werror -std=c11 -Ifw/include fw/ebcdic/codepages.c fw/ds5250/ds5250.c fw/print/scs_print.c fw/sna/llc2.c fw/sna/dlsw.c fw/sna/sna_controller.c tests/test_m9_sna.c -o $(BUILD_DIR)/test_m9_sna
	$(BUILD_DIR)/test_m9_sna
	$(RV_GCC) -march=rv32im -mabi=ilp32 -Os -Wall -Wextra -Werror -std=c11 -ffreestanding -Ifw/include -c fw/sna/sna_controller.c -o $(BUILD_DIR)/sna_controller.o

test-m8: dirs
	$(HOST_CC) -Wall -Wextra -Werror -std=c11 -Ifw/include fw/sna/llc2.c fw/sna/dlsw.c tests/test_m8_llc2_dlsw.c -o $(BUILD_DIR)/test_m8_llc2_dlsw
	$(BUILD_DIR)/test_m8_llc2_dlsw
	$(RV_GCC) -march=rv32im -mabi=ilp32 -Os -Wall -Wextra -Werror -std=c11 -ffreestanding -Ifw/include -c fw/sna/llc2.c -o $(BUILD_DIR)/llc2.o
	$(RV_GCC) -march=rv32im -mabi=ilp32 -Os -Wall -Wextra -Werror -std=c11 -ffreestanding -Ifw/include -c fw/sna/dlsw.c -o $(BUILD_DIR)/dlsw.o

test-m7: dirs
	$(IVERILOG) -g2001 -o $(BUILD_DIR)/tb_pano5250_m7_crypto.vvp rtl/crypto/pano5250_aes128.v rtl/crypto/pano5250_sha256.v sim/tb_pano5250_m7_crypto.v
	$(VVP) $(BUILD_DIR)/tb_pano5250_m7_crypto.vvp
	$(HOST_CC) -Wall -Wextra -Werror -std=c11 -Ifw/include fw/tls/tls_client.c tests/test_m7_tls.c -o $(BUILD_DIR)/test_m7_tls
	$(BUILD_DIR)/test_m7_tls
	$(RV_GCC) -march=rv32im -mabi=ilp32 -Os -Wall -Wextra -Werror -std=c11 -ffreestanding -Ifw/include -c fw/tls/tls_client.c -o $(BUILD_DIR)/tls_client.o

test-m6: dirs
	$(HOST_CC) -Wall -Wextra -Werror -std=c11 -Ifw/include fw/ebcdic/codepages.c fw/ds5250/ds5250.c fw/print/scs_print.c fw/tn5250/tn5250.c tests/test_m6_tn5250_print.c -o $(BUILD_DIR)/test_m6_tn5250_print
	$(BUILD_DIR)/test_m6_tn5250_print
	$(RV_GCC) -march=rv32im -mabi=ilp32 -Os -Wall -Wextra -Werror -std=c11 -ffreestanding -Ifw/include -c fw/print/scs_print.c -o $(BUILD_DIR)/scs_print.o
	$(RV_GCC) -march=rv32im -mabi=ilp32 -Os -Wall -Wextra -Werror -std=c11 -ffreestanding -Ifw/include -c fw/tn5250/tn5250.c -o $(BUILD_DIR)/tn5250.o

test-m5: dirs
	$(HOST_CC) -Wall -Wextra -Werror -std=c11 -Ifw/include fw/ebcdic/codepages.c fw/ds5250/ds5250.c fw/ds5250/session_mgr.c tests/test_m5_ds5250.c -o $(BUILD_DIR)/test_m5_ds5250
	$(BUILD_DIR)/test_m5_ds5250
	$(RV_GCC) -march=rv32im -mabi=ilp32 -Os -Wall -Wextra -Werror -std=c11 -ffreestanding -Ifw/include -c fw/ds5250/ds5250.c -o $(BUILD_DIR)/ds5250.o
	$(RV_GCC) -march=rv32im -mabi=ilp32 -Os -Wall -Wextra -Werror -std=c11 -ffreestanding -Ifw/include -c fw/ds5250/session_mgr.c -o $(BUILD_DIR)/session_mgr.o

test-m4: dirs
	$(IVERILOG) -g2001 -o $(BUILD_DIR)/tb_pano5250_m4_eth.vvp rtl/net/pano5250_eth_mac.v sim/tb_pano5250_m4_eth.v
	$(VVP) $(BUILD_DIR)/tb_pano5250_m4_eth.vvp
	$(HOST_CC) -Wall -Wextra -Werror -std=c11 -Ifw/include fw/storage/ptcf_config.c fw/net/net_stack.c tests/test_m4_net_ptcf.c -o $(BUILD_DIR)/test_m4_net_ptcf
	$(BUILD_DIR)/test_m4_net_ptcf
	$(RV_GCC) -march=rv32im -mabi=ilp32 -Os -Wall -Wextra -Werror -std=c11 -ffreestanding -Ifw/include -c fw/storage/ptcf_config.c -o $(BUILD_DIR)/ptcf_config.o
	$(RV_GCC) -march=rv32im -mabi=ilp32 -Os -Wall -Wextra -Werror -std=c11 -ffreestanding -Ifw/include -c fw/net/net_stack.c -o $(BUILD_DIR)/net_stack.o

test-m3: dirs
	$(HOST_CC) -Wall -Wextra -Werror -std=c11 -Ifw/include fw/ebcdic/codepages.c fw/input/hid_keymap.c tests/test_m3_input_ebcdic.c -o $(BUILD_DIR)/test_m3_input_ebcdic
	$(BUILD_DIR)/test_m3_input_ebcdic
	$(RV_GCC) -march=rv32im -mabi=ilp32 -Os -Wall -Wextra -Werror -std=c11 -ffreestanding -Ifw/include -c fw/ebcdic/codepages.c -o $(BUILD_DIR)/codepages.o
	$(RV_GCC) -march=rv32im -mabi=ilp32 -Os -Wall -Wextra -Werror -std=c11 -ffreestanding -Ifw/include -c fw/input/hid_keymap.c -o $(BUILD_DIR)/hid_keymap.o

test-m2: font
	$(IVERILOG) -g2001 -o $(BUILD_DIR)/tb_pano5250_m2.vvp rtl/audio/pano5250_audio.v sim/tb_pano5250_m2.v
	$(VVP) $(BUILD_DIR)/tb_pano5250_m2.vvp
	$(HOST_CC) -Wall -Wextra -Werror -std=c11 -Ifw/include fw/ui/setup_ui.c tests/test_m2_setup_ui.c -o $(BUILD_DIR)/test_m2_setup_ui
	$(BUILD_DIR)/test_m2_setup_ui
	$(RV_GCC) -march=rv32im -mabi=ilp32 -Os -Wall -Wextra -Werror -std=c11 -ffreestanding -Ifw/include -c fw/ui/setup_ui.c -o $(BUILD_DIR)/setup_ui.o

test-m1: font fw-m1
	$(IVERILOG) -g2001 -o $(BUILD_DIR)/tb_pano5250_m1.vvp $(SOC_RTL) sim/tb_pano5250_m1.v
	$(VVP) $(BUILD_DIR)/tb_pano5250_m1.vvp

lint: font fw-m1
	$(VERILATOR) --lint-only -Wall --top-module pano5250_m0_top $(TOP_RTL)
	$(VERILATOR) --lint-only -Wall --top-module pano5250_soc $(SOC_RTL)
	@echo "Verilator lint PASS"

synth-g2: font
	@mkdir -p $(BUILD_DIR)/synth
	$(YOSYS) -q -l $(BUILD_DIR)/synth/yosys_xc6s.log -p "\
		read_verilog $(TOP_RTL); \
		chparam -set FONT_HEX \"$(CURDIR)/$(FONT_HEX)\" pano5250_m0_top; \
		synth_xilinx -family xc6s -ise -flatten -nowidelut -top pano5250_m0_top; \
		stat"
	@echo "=== Yosys xc6s (G2 / G2C / DZ22-2) Summary ==="
	@grep -E "Number of cells:|LUT|FD|RAMB16|RAMB8|RAM64|RAM32|DSP48|BUFG" $(BUILD_DIR)/synth/yosys_xc6s.log | tail -n 30

synth-g1: font
	@mkdir -p $(BUILD_DIR)/synth
	$(YOSYS) -q -l $(BUILD_DIR)/synth/yosys_xc3s.log -p "\
		read_verilog $(TOP_RTL); \
		chparam -set FONT_HEX \"$(CURDIR)/$(FONT_HEX)\" pano5250_m0_top; \
		synth_xilinx -family xc3s -ise -flatten -nowidelut -top pano5250_m0_top; \
		stat"
	@echo "=== Yosys xc3s (G1 XC3S1600E) Summary ==="
	@grep -E "Number of cells:|LUT|FD|RAMB16|RAMB8|RAM64|RAM32|DSP48|BUFG" $(BUILD_DIR)/synth/yosys_xc3s.log | tail -n 30

synth-check: synth-g2 synth-g1

clean:
	rm -rf $(BUILD_DIR)
