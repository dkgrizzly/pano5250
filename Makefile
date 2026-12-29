# SPDX-License-Identifier: MIT
# Pano5250 — Top-level Makefile (M0: Font ROM, Sim, Lint, Yosys Synth Checks)

SHELL     := /bin/bash
PYTHON    ?= python3
IVERILOG  ?= iverilog
VVP       ?= vvp
VERILATOR ?= verilator
YOSYS     ?= yosys

BUILD_DIR := build
FONT_HEX  := $(BUILD_DIR)/font_8x16.hex

VIDEO_RTL := \
	rtl/video/pano5250_timing.v \
	rtl/video/pano5250_font_rom.v \
	rtl/video/pano5250_display.v

TOP_RTL := \
	$(VIDEO_RTL) \
	rtl/top/pano5250_m0_top.v

.PHONY: help dirs font test-m0 lint synth-g2 synth-g1 synth-check clean

help:
	@echo "Pano5250 Makefile targets:"
	@echo "  font         Generate build/font_8x16.hex (256 glyphs x 16 rows)"
	@echo "  test-m0      Run self-checking Icarus Verilog M0 testbench"
	@echo "  lint         Run Verilator --lint-only -Wall across all RTL"
	@echo "  synth-g2     Yosys xc6s synthesis check (G2 / G2C / DZ22-2)"
	@echo "  synth-g1     Yosys xc3s synthesis check (G1 XC3S1600E)"
	@echo "  synth-check  Run both synth-g2 and synth-g1"
	@echo "  clean        Remove build outputs"

dirs:
	@mkdir -p $(BUILD_DIR)

font: dirs
	$(PYTHON) tools/gen_font_rom.py -o $(FONT_HEX)

test-m0: font
	$(IVERILOG) -g2001 -Wall -o $(BUILD_DIR)/tb_pano5250_m0.vvp $(TOP_RTL) sim/tb_pano5250_m0.v
	$(VVP) $(BUILD_DIR)/tb_pano5250_m0.vvp

lint: font
	$(VERILATOR) --lint-only -Wall --top-module pano5250_m0_top $(TOP_RTL)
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
