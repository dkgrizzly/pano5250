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
FONT_ROM_5291 ?= $(HOME)/5291_U9_7362987_2732.bin
FONT_ROM_5291_FLAG := $(if $(filter none,$(FONT_ROM_5291)),--rom5291 none,$(if $(wildcard $(FONT_ROM_5291)),--rom5291 "$(FONT_ROM_5291)",))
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
	rtl/net/pano5250_mdio.v \
	rtl/net/pano5250_eth_gmii.v \
	rtl/crypto/pano5250_aes128.v \
	rtl/crypto/pano5250_sha256.v \
	rtl/crypto/pano5250_crypto_mmio.v \
	rtl/periph/pano5250_usb_bridge.v \
	rtl/periph/pano5250_ulpi_host.v \
	rtl/periph/pano5250_isp1760_bridge.v \
	rtl/soc/pano5250_soc.v

TOP_RTL := \
	$(VIDEO_RTL) \
	rtl/top/pano5250_m0_top.v

ISE_SETTINGS ?= /opt/Xilinx/14.7/ISE_DS/settings64.sh
XC3SPROG       ?= xc3sprog
OPENFPGALOADER ?= /home/grizzly/.local/bin/openFPGALoader
G2_PART        := xc6slx150-2-fgg484
G1_PART        := xc3s1600e-5-fg320
FW_G2_H1_HEX   := $(BUILD_DIR)/fw_g2_h1.hex
FW_G2_H2_HEX   := $(BUILD_DIR)/fw_g2_h2.hex
FW_G1_LIVE_HEX     := $(BUILD_DIR)/fw_g1_live.hex
FW_G1_LIVE_HI_HEX  := $(BUILD_DIR)/fw_g1_live_hi.hex
FW_G1_LIVE_ROM_HEX := $(BUILD_DIR)/fw_g1_live_rom.hex

G1_LIVE_FW_SRCS := \
	fw/boot/start.S \
	fw/common/libc_mini.c \
	fw/storage/ptcf_config.c \
	fw/storage/spi_flash.c \
	fw/ui/setup_ui.c \
	fw/ebcdic/codepages.c \
	fw/input/hid_keymap.c \
	fw/usb/isp1760_host.c \
	fw/usb/hid_report.c \
	fw/net/net_stack.c \
	fw/net/dhcp_broker.c \
	fw/ds5250/ds5250.c \
	fw/print/scs_print.c \
	fw/tn5250/tn5250.c \
	fw/app/g1_solstice_live.c

H2_FW_SRCS := \
	fw/boot/start.S \
	fw/common/libc_mini.c \
	fw/ebcdic/codepages.c \
	fw/input/hid_keymap.c \
	fw/input/usb_hid_host.c \
	fw/net/net_stack.c \
	fw/ds5250/ds5250.c \
	fw/print/scs_print.c \
	fw/tn5250/tn5250.c \
	fw/app/g2_solstice_live.c

BOARD_G2_RTL := rtl/boards/ch7301c_init.v rtl/boards/g2_clk_dvi.v
BOARD_G1_RTL := rtl/boards/g1_ics307_cfg.v rtl/boards/g1_clk_vga.v
G2_RTL := $(SOC_RTL) $(BOARD_G2_RTL) rtl/top/pano5250_g2_top.v
G1_RTL := $(SOC_RTL) rtl/mem/lpddr_phy_s3e.v rtl/mem/lpddr_ctrl.v $(BOARD_G1_RTL) rtl/top/pano5250_g1_top.v

APP_SRCS := \
	fw/boot/start.S \
	fw/common/libc_mini.c \
	fw/storage/ptcf_config.c \
	fw/ui/setup_ui.c \
	fw/ebcdic/codepages.c \
	fw/input/hid_keymap.c \
	fw/net/net_stack.c \
	fw/ds5250/ds5250.c \
	fw/ds5250/session_mgr.c \
	fw/print/scs_print.c \
	fw/tn5250/tn5250.c \
	fw/tls/tls_client.c \
	fw/sna/llc2.c \
	fw/sna/dlsw.c \
	fw/sna/sna_controller.c \
	fw/app/main.c

.PHONY: help dirs font fw-m1 fw-g2 fw-g1 test-m0 test-m1 test-m2 test-m3 test-m4 test-m5 test-m6 test-m7 test-m8 test-m9 test-all lint synth-g2 synth-g1 synth-check check-all clean

help:
	@echo "Pano5250 Makefile targets:"
	@echo "  font         Generate build/font_8x16.hex (uses FONT_ROM_5291 if present, else clean-room; FONT_ROM_5291=none disables)"
	@echo "  fw-m1        Compile bare-metal RV32IM M1 self-test firmware"
	@echo "  fw-g2        Compile monolithic RV32IM firmware for G2/G2C/DZ22-2 (8 sessions)"
	@echo "  fw-g1        Compile monolithic RV32IM firmware for G1 (4 sessions)"
	@echo "  test-m0..m9  Run milestone RTL and host C test suites"
	@echo "  test-all     Run all milestone tests (M0 through M9)"
	@echo "  lint         Run Verilator --lint-only -Wall across all RTL tops"
	@echo "  synth-g2     Yosys xc6s synthesis check on pano5250_g2_top"
	@echo "  synth-g1     Yosys xc3s synthesis check on pano5250_g1_top"
	@echo "  synth-check  Run both synth-g2 and synth-g1"
	@echo "  check-all    Run fw-g2, fw-g1, test-all, lint, and synth-check"
	@echo "  clean        Remove build outputs"

dirs:
	@mkdir -p $(BUILD_DIR)

$(FONT_HEX): tools/gen_font_rom.py $(wildcard $(FONT_ROM_5291))
	@mkdir -p $(BUILD_DIR)
	$(PYTHON) tools/gen_font_rom.py -o $(FONT_HEX) $(FONT_ROM_5291_FLAG)

font: dirs
	$(PYTHON) tools/gen_font_rom.py -o $(FONT_HEX) $(FONT_ROM_5291_FLAG)

fw-m1: dirs
	$(RV_GCC) -march=rv32im -mabi=ilp32 -Os -Wall -Wextra -Werror -ffreestanding -nostdlib \
		-Ifw/include -T fw/boot/link.ld fw/boot/start.S fw/boot/m1_selftest.c -o $(BUILD_DIR)/fw_m1.elf
	$(RV_OBJCPY) -O binary $(BUILD_DIR)/fw_m1.elf $(BUILD_DIR)/fw_m1.bin
	$(PYTHON) tools/bin2hex32.py $(BUILD_DIR)/fw_m1.bin -o $(FW_M1_HEX) --words 4096

fw-g2-h1: dirs
	$(RV_GCC) -march=rv32im -mabi=ilp32 -Os -Wall -Wextra -Werror -ffreestanding -nostdlib \
		-Ifw/include -T fw/boot/link_32k.ld fw/boot/start.S fw/boot/g2_h1_bringup.c -o $(BUILD_DIR)/fw_g2_h1.elf
	$(RV_OBJCPY) -O binary $(BUILD_DIR)/fw_g2_h1.elf $(BUILD_DIR)/fw_g2_h1.bin
	$(PYTHON) tools/bin2hex32.py $(BUILD_DIR)/fw_g2_h1.bin -o $(FW_G2_H1_HEX) --words 8192

fw-g2-h2: dirs
	$(RV_GCC) -march=rv32im -mabi=ilp32 -Os -Wall -Wextra -Werror -std=c11 -ffreestanding -nostdlib \
		-DNET_MAX_SOCKETS=2 -Ifw/include -T fw/boot/link_128k.ld $(H2_FW_SRCS) -lgcc -o $(BUILD_DIR)/fw_g2_h2.elf
	$(RV_OBJCPY) -O binary $(BUILD_DIR)/fw_g2_h2.elf $(BUILD_DIR)/fw_g2_h2.bin
	@ls -lh $(BUILD_DIR)/fw_g2_h2.bin
	$(PYTHON) tools/bin2hex32.py $(BUILD_DIR)/fw_g2_h2.bin -o $(FW_G2_H2_HEX) --words 32768

fw-g1-live: dirs
	$(RV_GCC) -march=rv32im -mabi=ilp32 -Os -fno-inline-small-functions -flto -msave-restore -msmall-data-limit=0 \
		-Wall -Wextra -Werror -std=c11 -ffreestanding -nostdlib \
		-ffunction-sections -fdata-sections -Wl,--gc-sections \
		-Wl,-u,memcpy -Wl,-u,memset -Wl,-u,memmove -Wl,-u,memcmp \
		-DNET_MAX_SOCKETS=8 -DNET_TCP_RX_BUF=4096 -DNET_NO_RAW_L2 -DDS5250_MAX_ROWS=27 -DDS5250_MAX_COLS=132 \
		-DTN5250_RX_RECORD_SIZE=4096 -DTN5250_TX_BUF_SIZE=2048 \
		-DDS5250_MAX_FIELDS=64 -DDS5250_MAX_BTNS=16 \
		-DSETUP_UI_MMIO_ONLY -DISP_CFG_BUF_BYTES=256 -DISP_USB_NO_LOG -DG1_LPDDR_BOOT -Wl,-u,lpddr_boot_init \
		-DHID_MAX_REPORTS=4 -DHID_MAX_SLOTS=4 -DHID_MAX_BUTTONS=4 -DHID_NO_LED_OUT \
		-Ifw/include -Ifw/usb -T fw/boot/link_g1_lpddr.ld $(G1_LIVE_FW_SRCS) -lgcc -o $(BUILD_DIR)/fw_g1_live.elf
	riscv64-unknown-elf-size $(BUILD_DIR)/fw_g1_live.elf
	$(RV_OBJCPY) -O binary -j .text -j .data $(BUILD_DIR)/fw_g1_live.elf $(BUILD_DIR)/fw_g1_live.bin
	$(RV_OBJCPY) -O binary -j .rotext -j .rodata $(BUILD_DIR)/fw_g1_live.elf $(BUILD_DIR)/fw_g1_live_rom.bin
	@ls -lh $(BUILD_DIR)/fw_g1_live.bin $(BUILD_DIR)/fw_g1_live_rom.bin
	$(PYTHON) tools/bin2hex32.py $(BUILD_DIR)/fw_g1_live.bin -o $(FW_G1_LIVE_HEX) --words 8192 --slice
	$(PYTHON) tools/bin2hex32.py $(BUILD_DIR)/fw_g1_live.bin -o $(FW_G1_LIVE_HI_HEX) --skip-words 8192 --words 4096 --slice
	$(PYTHON) tools/bin2hex32.py $(BUILD_DIR)/fw_g1_live_rom.bin -o $(FW_G1_LIVE_ROM_HEX) --words 2048

test-dhcp-broker: dirs
	$(HOST_CC) -Wall -Wextra -Werror -std=c11 -Ifw/include \
		fw/net/net_stack.c fw/net/dhcp_broker.c tests/test_dhcp_broker.c -o $(BUILD_DIR)/test_dhcp_broker
	$(BUILD_DIR)/test_dhcp_broker

test-g1-vmodes-rtl: $(FONT_HEX)
	$(IVERILOG) -g2001 -o $(BUILD_DIR)/tb_pano5250_vmodes.vvp \
		$(VIDEO_RTL) rtl/boards/g1_ics307_cfg.v sim/tb_pano5250_vmodes.v
	$(VVP) $(BUILD_DIR)/tb_pano5250_vmodes.vvp

test-g1-lpddr-rtl: dirs
	$(IVERILOG) -g2001 -DSIMULATION -o $(BUILD_DIR)/tb_pano5250_g1_lpddr.vvp \
		rtl/mem/lpddr_phy_s3e.v rtl/mem/lpddr_ctrl.v sim/models/lpddr_model.v sim/tb_pano5250_g1_lpddr.v
	$(VVP) $(BUILD_DIR)/tb_pano5250_g1_lpddr.vvp

test-g1-usb-rtl: dirs
	$(IVERILOG) -g2001 -o $(BUILD_DIR)/tb_pano5250_g1_usb.vvp rtl/periph/pano5250_isp1760_bridge.v sim/tb_pano5250_g1_usb.v
	$(VVP) $(BUILD_DIR)/tb_pano5250_g1_usb.vvp

test-g1-usb-hid: dirs
	$(HOST_CC) -Wall -Wextra -Werror -std=c11 -DHID_REPORT_HOST_ONLY -Ifw/include -Ifw/usb \
		fw/input/hid_keymap.c fw/usb/hid_report.c tests/test_g1_usb_hid.c -o $(BUILD_DIR)/test_g1_usb_hid
	$(BUILD_DIR)/test_g1_usb_hid

test-h3-usb: dirs
	$(IVERILOG) -g2001 -o $(BUILD_DIR)/tb_pano5250_h3_ulpi.vvp rtl/periph/pano5250_ulpi_host.v sim/tb_pano5250_h3_ulpi.v
	$(VVP) $(BUILD_DIR)/tb_pano5250_h3_ulpi.vvp
	$(HOST_CC) -Wall -Wextra -Werror -std=c11 -Ifw/include fw/ebcdic/codepages.c fw/input/hid_keymap.c fw/input/usb_hid_host.c fw/ds5250/ds5250.c tests/test_h3_usb_hid.c -o $(BUILD_DIR)/test_h3_usb_hid
	$(BUILD_DIR)/test_h3_usb_hid
	$(RV_GCC) -march=rv32im -mabi=ilp32 -Os -Wall -Wextra -Werror -std=c11 -ffreestanding -Ifw/include -c fw/input/usb_hid_host.c -o $(BUILD_DIR)/usb_hid_host.o

test-h2-gmii: dirs
	$(IVERILOG) -g2001 -o $(BUILD_DIR)/tb_pano5250_h2_gmii.vvp rtl/net/pano5250_mdio.v rtl/net/pano5250_eth_gmii.v sim/tb_pano5250_h2_gmii.v
	$(VVP) $(BUILD_DIR)/tb_pano5250_h2_gmii.vvp

fw-g2: dirs
	$(RV_GCC) -march=rv32im -mabi=ilp32 -Os -Wall -Wextra -Werror -std=c11 -ffreestanding -nostdlib \
		-DPANO5250_MAX_SESSIONS=8 -Ifw/include -T fw/app/link_app.ld $(APP_SRCS) -lgcc -o $(BUILD_DIR)/fw_g2.elf
	$(RV_OBJCPY) -O binary $(BUILD_DIR)/fw_g2.elf $(BUILD_DIR)/fw_g2.bin
	@ls -lh $(BUILD_DIR)/fw_g2.bin

fw-g1: dirs
	$(RV_GCC) -march=rv32im -mabi=ilp32 -Os -Wall -Wextra -Werror -std=c11 -ffreestanding -nostdlib \
		-DPANO5250_MAX_SESSIONS=4 -Ifw/include -T fw/app/link_app.ld $(APP_SRCS) -lgcc -o $(BUILD_DIR)/fw_g1.elf
	$(RV_OBJCPY) -O binary $(BUILD_DIR)/fw_g1.elf $(BUILD_DIR)/fw_g1.bin
	@ls -lh $(BUILD_DIR)/fw_g1.bin

test-all: test-m0 test-m1 test-m2 test-m3 test-m4 test-m5 test-m6 test-m7 test-m8 test-m9

check-all: fw-g2 fw-g1 test-all lint synth-check

test-m0: $(FONT_HEX)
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

test-m2: $(FONT_HEX)
	$(IVERILOG) -g2001 -o $(BUILD_DIR)/tb_pano5250_m2.vvp rtl/audio/pano5250_audio.v sim/tb_pano5250_m2.v
	$(VVP) $(BUILD_DIR)/tb_pano5250_m2.vvp
	$(HOST_CC) -Wall -Wextra -Werror -std=c11 -Ifw/include fw/storage/ptcf_config.c fw/ui/setup_ui.c tests/test_m2_setup_ui.c -o $(BUILD_DIR)/test_m2_setup_ui
	$(BUILD_DIR)/test_m2_setup_ui
	$(RV_GCC) -march=rv32im -mabi=ilp32 -Os -Wall -Wextra -Werror -std=c11 -ffreestanding -Ifw/include -c fw/ui/setup_ui.c -o $(BUILD_DIR)/setup_ui.o

test-m1: $(FONT_HEX) fw-m1
	$(IVERILOG) -g2001 -o $(BUILD_DIR)/tb_pano5250_m1.vvp $(SOC_RTL) sim/tb_pano5250_m1.v
	$(VVP) $(BUILD_DIR)/tb_pano5250_m1.vvp

lint: $(FONT_HEX) fw-m1 fw-g2-h2 fw-g1-live
	$(VERILATOR) --lint-only -Wall --top-module pano5250_m0_top $(TOP_RTL)
	$(VERILATOR) --lint-only -Wall --top-module pano5250_soc $(SOC_RTL)
	$(VERILATOR) --lint-only -Wall --top-module pano5250_g2_top $(G2_RTL) rtl/boards/xilinx_sim_stubs.v
	$(VERILATOR) --lint-only -Wall --top-module pano5250_g1_top $(G1_RTL) rtl/boards/xilinx_sim_stubs.v
	@echo "Verilator lint PASS"

yosys-g2: $(FONT_HEX) fw-g2-h2
	@mkdir -p $(BUILD_DIR)/ise_g2
	$(YOSYS) -q -l $(BUILD_DIR)/ise_g2/yosys_g2.log -p "\
		read_verilog $(G2_RTL); \
		chparam -set BOOT_HEX \"$(CURDIR)/$(FW_G2_H2_HEX)\" -set FONT_HEX \"$(CURDIR)/$(FONT_HEX)\" pano5250_g2_top; \
		synth_xilinx -family xc6s -ise -flatten -nowidelut -top pano5250_g2_top; \
		delete t:\$$scopeinfo; \
		stat; \
		setundef -zero t:RAMB16*; \
		write_edif -pvector ang $(BUILD_DIR)/ise_g2/pano5250_g2.edif"
	$(PYTHON) tools/fix_edif_ise.py $(BUILD_DIR)/ise_g2/pano5250_g2.edif
	@echo "=== Yosys G2 EDIF Summary ==="
	@grep -E "Number of cells:|LUT|FD|RAMB16|ODDR2|PLL_BASE|IOBUF|BUFGMUX|BUFG" $(BUILD_DIR)/ise_g2/yosys_g2.log | tail -n 22

ise-g2:
	@test -f "$(ISE_SETTINGS)" || (echo "ERROR: ISE settings not found at $(ISE_SETTINGS)" && exit 1)
	set -e; source "$(ISE_SETTINGS)" >/dev/null 2>&1; \
	cd $(BUILD_DIR)/ise_g2 && \
	ngdbuild -aul -p $(G2_PART) -uc ../../constraints/pano_g2.ucf pano5250_g2.edif pano5250_g2.ngd && \
	map -p $(G2_PART) -timing -ol high -pr b -register_duplication on -w -o pano5250_g2_map.ncd pano5250_g2.ngd pano5250_g2.pcf && \
	par -ol high -w pano5250_g2_map.ncd pano5250_g2.ncd pano5250_g2.pcf && \
	trce -v 3 -s 2 -n 5 -fastpaths pano5250_g2.ncd pano5250_g2.pcf -o pano5250_g2.twr && \
	bitgen -w -g Binary:Yes -g StartupClk:JtagClk -g Compress pano5250_g2.ncd pano5250_g2_jtag.bit pano5250_g2.pcf
	@grep -E "Timing errors:|0 errors" $(BUILD_DIR)/ise_g2/pano5250_g2.twr | head -n 5 || true

bit-g2: yosys-g2 ise-g2

prog-g2:
	$(XC3SPROG) -c xpc $(BUILD_DIR)/ise_g2/pano5250_g2_jtag.bit

yosys-g1: $(FONT_HEX) fw-g1-live
	@mkdir -p $(BUILD_DIR)/ise_g1
	$(YOSYS) -q -l $(BUILD_DIR)/ise_g1/yosys_g1.log -p "\
		read_verilog $(G1_RTL); \
		chparam -set BOOT_HEX \"$(CURDIR)/$(FW_G1_LIVE_HEX)\" -set BOOT_HI_HEX \"$(CURDIR)/$(FW_G1_LIVE_HI_HEX)\" -set BOOT_ROM_HEX \"$(CURDIR)/$(FW_G1_LIVE_ROM_HEX)\" -set FONT_HEX \"$(CURDIR)/$(FONT_HEX)\" pano5250_g1_top; \
		synth_xilinx -family xc3se -ise -flatten -nowidelut -top pano5250_g1_top; \
		delete t:\$$scopeinfo; \
		stat; \
		setundef -zero t:RAMB16*; \
		write_edif -pvector ang $(BUILD_DIR)/ise_g1/pano5250_g1.edif"
	$(PYTHON) tools/fix_edif_ise.py $(BUILD_DIR)/ise_g1/pano5250_g1.edif
	@echo "=== Yosys G1 EDIF Summary ==="
	@grep -E "Number of cells:|LUT|FD|RAMB16|ODDR2|DCM_SP|IOBUF|BUFG" $(BUILD_DIR)/ise_g1/yosys_g1.log | tail -n 25

ise-g1:
	@test -f "$(ISE_SETTINGS)" || (echo "ERROR: ISE settings not found at $(ISE_SETTINGS)" && exit 1)
	set -e; source "$(ISE_SETTINGS)" >/dev/null 2>&1; \
	cd $(BUILD_DIR)/ise_g1 && \
	ngdbuild -aul -p $(G1_PART) -uc ../../constraints/pano_g1.ucf pano5250_g1.edif pano5250_g1.ngd && \
	map -p $(G1_PART) -timing -ol high -xe n -register_duplication on -pr b -t 7 -w -o pano5250_g1_map.ncd pano5250_g1.ngd pano5250_g1.pcf && \
	par -ol high -xe n -t 7 -w pano5250_g1_map.ncd pano5250_g1.ncd pano5250_g1.pcf && \
	$(PYTHON) ../../tools/g1_route_patch.py pano5250_g1.ncd pano5250_g1.pcf pano5250_g1.ncd && \
	trce -v 3 -s 5 -n 5 -fastpaths pano5250_g1.ncd pano5250_g1.pcf -o pano5250_g1.twr && \
	bitgen -w -g Binary:Yes -g StartupClk:Cclk pano5250_g1.ncd pano5250_g1.bit pano5250_g1.pcf && \
	bitgen -w -g Binary:Yes -g StartupClk:JtagClk pano5250_g1.ncd pano5250_g1_jtag.bit pano5250_g1.pcf
	@grep -E "Timing errors:|0 errors" $(BUILD_DIR)/ise_g1/pano5250_g1.twr | head -n 5 || true

bit-g1: yosys-g1 ise-g1

prog-g1:
	$(OPENFPGALOADER) -c dirtyJtag $(BUILD_DIR)/ise_g1/pano5250_g1_jtag.bit

synth-g2: $(FONT_HEX) fw-g2-h2
	@mkdir -p $(BUILD_DIR)/synth
	$(YOSYS) -q -l $(BUILD_DIR)/synth/yosys_g2_xc6s.log -p "\
		read_verilog $(G2_RTL); \
		chparam -set BOOT_HEX \"$(CURDIR)/$(FW_G2_H2_HEX)\" -set FONT_HEX \"$(CURDIR)/$(FONT_HEX)\" pano5250_g2_top; \
		synth_xilinx -family xc6s -ise -flatten -nowidelut -top pano5250_g2_top; \
		stat"
	@echo "=== Yosys xc6s (pano5250_g2_top: G2 / G2C / DZ22-2) Summary ==="
	@grep -E "Number of cells:|LUT|FD|RAMB16|RAMB8|RAM64|RAM32|DSP48|BUFG" $(BUILD_DIR)/synth/yosys_g2_xc6s.log | tail -n 30

synth-g1: $(FONT_HEX) fw-g1-live
	@mkdir -p $(BUILD_DIR)/synth
	$(YOSYS) -q -l $(BUILD_DIR)/synth/yosys_g1_xc3s.log -p "\
		read_verilog $(G1_RTL); \
		chparam -set BOOT_HEX \"$(CURDIR)/$(FW_G1_LIVE_HEX)\" -set BOOT_HI_HEX \"$(CURDIR)/$(FW_G1_LIVE_HI_HEX)\" -set BOOT_ROM_HEX \"$(CURDIR)/$(FW_G1_LIVE_ROM_HEX)\" -set FONT_HEX \"$(CURDIR)/$(FONT_HEX)\" pano5250_g1_top; \
		synth_xilinx -family xc3se -ise -flatten -nowidelut -top pano5250_g1_top; \
		stat"
	@echo "=== Yosys xc3se (pano5250_g1_top: G1 XC3S1600E) Summary ==="
	@grep -E "Number of cells:|LUT|FD|RAMB16|RAMB8|RAM64|RAM32|DSP48|BUFG" $(BUILD_DIR)/synth/yosys_g1_xc3s.log | tail -n 30

synth-check: synth-g2 synth-g1

clean:
	rm -rf $(BUILD_DIR)
