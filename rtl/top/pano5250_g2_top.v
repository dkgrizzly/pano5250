// SPDX-License-Identifier: MIT
// Pano5250 — Top-level wrapper for Pano Logic G2 Rev A/B, G2 Rev C, and DZ22-2
//
// Phase H1 hardware bring-up wiring:
//   - Spartan-6 PLL (125 MHz -> 108.333 MHz pix, 50 MHz sys, 24.074 MHz USB hub)
//   - CH7301C open-drain I2C initializer (0x76 DVI0, 0x75 DVI1)
//   - ODDR2 12-bit DDR RGB888 output on DVI0
//   - eth_rst_n held HIGH permanently (Marvell 88E1119R supplies osc_clk!)

module pano5250_g2_top #(
    parameter BOOT_HEX      = "build/fw_g2_h2.hex",
    parameter FONT_HEX      = "build/font_8x16.hex",
    parameter BOARD_DZ22    = 0,
    parameter NUM_HEADS     = 2,
    parameter ENABLE_CRYPTO = 0
) (
    input  wire        osc_clk,
    input  wire        button,
    output wire        led_red,
    output wire        led_green,
    output wire        led_blue,

    output wire        uart_txd,
    input  wire        uart_rxd,

    output wire        spi_cs_n,
    output wire        spi_clk,
    output wire        spi_mosi,
    input  wire        spi_miso,

    // Ethernet PHY (Marvell 88E1119R GMII / MII + MDIO)
    output wire        eth_rst_n,
    output wire        eth_mdc,
    inout  wire        eth_mdio,
    output wire        eth_gtx_clk,
    input  wire        eth_txc,
    output wire        eth_txen,
    output wire        eth_txer,
    output wire [7:0]  eth_txd,
    input  wire        eth_rxc,
    input  wire        eth_rxdv,
    input  wire        eth_rxer,
    input  wire [7:0]  eth_rxd,

    // Audio codec (WM8750)
    output wire        audio_bclk,
    output wire        audio_daclrc,
    output wire        audio_dacdat,
    output wire        audio_scl,
    output wire        audio_sda,

    // USB PHY (SMSC USB3300 ULPI) & 4-port hub (SMSC USB2514)
    input  wire        ulpi_clk,
    input  wire        ulpi_dir,
    input  wire        ulpi_nxt,
    output wire        ulpi_stp,
    inout  wire [7:0]  ulpi_data,
    output wire        usb_reset,
    output wire        uhub_reset_n,
    output wire        uhub_clkin,

    // CH7301C encoder I2C (open-drain bidirectional)
    inout  wire        enc_scl,
    inout  wire        enc_sda,

    // Primary DVI0 (CH7301C 12-bit DDR)
    output wire [11:0] dvi0_data,
    output wire        dvi0_clk_p,
    output wire        dvi0_clk_n,
    output wire        dvi0_hsync,
    output wire        dvi0_vsync,
    output wire        dvi0_de,
    output wire        dvi0_reset_n,

    // Secondary DVI1 (CH7301C)
    output wire [11:0] dvi1_data,
    output wire        dvi1_clk_p,
    output wire        dvi1_hsync,
    output wire        dvi1_vsync,
    output wire        dvi1_de,
    output wire        dvi1_reset_n
);

    wire sys_clk, pix_clk, pll_locked;
    wire eth_tx_clk, eth_rx_clk, eth_mii_mode;
    wire eth_txen_soc;
    wire [7:0] eth_txd_soc;
    wire eth_mdio_o, eth_mdio_oe, eth_mdio_i;
    wire ulpi_clk_buf, ulpi_pll_locked;
    wire [7:0] ulpi_data_o, ulpi_data_i;
    wire ulpi_data_t, soc_uhub_reset_n;
    wire enc_scl_oe, enc_sda_oe, enc_scl_i, enc_sda_i;
    wire ch_init_done;
    wire [7:0] d0_r, d0_g, d0_b, d1_r, d1_g, d1_b;
    wire d0_hs, d0_vs, d0_de, d1_hs, d1_vs, d1_de;

    g2_clk_dvi u_clk_dvi (
        .osc_clk      (osc_clk),
        .sys_clk      (sys_clk),
        .pix_clk      (pix_clk),
        .uhub_clkin   (uhub_clkin),
        .dvi1_clk_p   (dvi1_clk_p),
        .pll_locked   (pll_locked),
        .rgb_r        (d0_r),
        .rgb_g        (d0_g),
        .rgb_b        (d0_b),
        .rgb1_r       (d1_r),
        .rgb1_g       (d1_g),
        .rgb1_b       (d1_b),
        .dvi0_data    (dvi0_data),
        .dvi0_clk_p   (dvi0_clk_p),
        .dvi0_clk_n   (dvi0_clk_n),
        .dvi1_data    (dvi1_data),
        .eth_mii_mode (eth_mii_mode),
        .eth_rxc      (eth_rxc),
        .eth_txc      (eth_txc),
        .eth_txen_i   (eth_txen_soc),
        .eth_txd_i    (eth_txd_soc),
        .eth_tx_clk   (eth_tx_clk),
        .eth_rx_clk   (eth_rx_clk),
        .eth_gtx_clk  (eth_gtx_clk),
        .eth_txen     (eth_txen),
        .eth_txd      (eth_txd),
        .eth_mdio_o   (eth_mdio_o),
        .eth_mdio_oe  (eth_mdio_oe),
        .eth_mdio_i   (eth_mdio_i),
        .eth_mdio     (eth_mdio),
        .ulpi_clk        (ulpi_clk),
        .usb_pll_rst     (usb_phy_rst || rst),
        .ulpi_clk_buf    (ulpi_clk_buf),
        .ulpi_pll_locked (ulpi_pll_locked),
        .ulpi_data_o     (ulpi_data_o),
        .ulpi_data_t     (ulpi_data_t),
        .ulpi_data_i     (ulpi_data_i),
        .ulpi_data       (ulpi_data),
        .enc_scl_oe   (enc_scl_oe),
        .enc_sda_oe   (enc_sda_oe),
        .enc_scl_i    (enc_scl_i),
        .enc_sda_i    (enc_sda_i),
        .enc_scl      (enc_scl),
        .enc_sda      (enc_sda)
    );

    // Synchronized reset held while PLL unlocks or active-low button pressed
    reg [11:0] por_cnt = 12'd0;
    wire       rst = !pll_locked || !(&por_cnt) || !button;
    always @(posedge sys_clk) begin
        if (!pll_locked || !button) por_cnt <= 12'd0;
        else if (!(&por_cnt)) por_cnt <= por_cnt + 12'd1;
    end

    ch7301c_init u_ch7301_init (
        .clk       (sys_clk),
        .rst       (rst),
        .scl_oe    (enc_scl_oe),
        .sda_oe    (enc_sda_oe),
        .scl_i     (enc_scl_i),
        .sda_i     (enc_sda_i),
        .init_done (ch_init_done)
    );

    wire [31:0] gpio_out;
    wire        cpu_halted;
    wire [31:0] cpu_pc;
    wire        usb_host_en, usb_phy_rst, usb_tx_valid;
    wire [7:0]  usb_tx_byte;
    wire        audio_scl_o, audio_sda_o;

    pano5250_soc #(
        .BOOT_HEX      (BOOT_HEX),
        .FONT_HEX      (FONT_HEX),
        .SRAM_WORDS    (32768),
        .SRAM_AW       (15),
        .NUM_HEADS     (NUM_HEADS),
        .ENABLE_CRYPTO (ENABLE_CRYPTO),
        .USE_GMII_ETH    (1),
        .USE_ULPI_USB    (1),
        .USE_ISP1760_USB (0),
        .UART_DIV      (16'd434),
        .AUDIO_DIV     (16'd16)
    ) u_soc (
        .clk          (sys_clk),
        .pix_clk      (pix_clk),
        .pix_clk_ready (1'b1),
        .rst          (rst),
        .uart_txd     (uart_txd),
        .uart_rxd     (uart_rxd),
        .spi_cs_n     (spi_cs_n),
        .spi_clk      (spi_clk),
        .spi_mosi     (spi_mosi),
        .spi_miso     (spi_miso),
        .gpio_out     (gpio_out),
        .gpio_in      ({30'd0, ch_init_done, button}),
        .audio_bclk   (audio_bclk),
        .audio_daclrc (audio_daclrc),
        .audio_dacdat (audio_dacdat),
        .audio_scl_o  (audio_scl_o),
        .audio_sda_o  (audio_sda_o),
        .audio_scl_i  (1'b1),
        .audio_sda_i  (1'b1),
        .usb_host_en     (usb_host_en),
        .usb_phy_rst     (usb_phy_rst),
        .uhub_reset_n    (soc_uhub_reset_n),
        .usb_irq_i       (1'b0),
        .usb_tx_byte     (usb_tx_byte),
        .usb_tx_valid    (usb_tx_valid),
        .usb_rx_byte     (8'd0),
        .usb_rx_valid    (1'b0),
        .ulpi_clk        (ulpi_clk_buf),
        .ulpi_pll_locked (ulpi_pll_locked),
        .ulpi_dir        (ulpi_dir),
        .ulpi_nxt        (ulpi_nxt),
        .ulpi_stp        (ulpi_stp),
        .ulpi_data_o     (ulpi_data_o),
        .ulpi_data_i     (ulpi_data_i),
        .ulpi_data_t     (ulpi_data_t),
        .usb_dcm_locked  (1'b0),
        /* verilator lint_off PINCONNECTEMPTY */
        .usb_cs_n        (),
        .usb_rd_n        (),
        .usb_wr_n        (),
        .usb_a           (),
        .usb_d_o         (),
        .usb_d_i         (16'd0),
        .usb_d_oe        (),
        .uhub_hs_ind     (1'b0),
        .uhub_scl_oe_n   (),
        .uhub_scl_i      (1'b1),
        .uhub_sda_oe_n   (),
        .uhub_sda_i      (1'b1),
        /* verilator lint_on PINCONNECTEMPTY */
        .eth_tx_clk   (eth_tx_clk),
        .eth_rx_clk   (eth_rx_clk),
        .eth_mii_mode (eth_mii_mode),
        .eth_tx_en    (eth_txen_soc),
        .eth_txd      (eth_txd_soc),
        .eth_rx_dv    (eth_rxdv),
        .eth_rxd      (eth_rxd),
        .eth_mdc      (eth_mdc),
        .eth_mdio_o   (eth_mdio_o),
        .eth_mdio_oe  (eth_mdio_oe),
        .eth_mdio_i   (eth_mdio_i),
        .lpddr_init_done (1'b0),
        /* verilator lint_off PINCONNECTEMPTY */
        .lpddr_rd_tap    (),
        .lpddr_req       (),
        .lpddr_we        (),
        .lpddr_addr      (),
        .lpddr_wdata     (),
        .lpddr_wstrb     (),
        /* verilator lint_on PINCONNECTEMPTY */
        .lpddr_rdata     (32'd0),
        .lpddr_rvalid    (1'b0),
        .lpddr_ready     (1'b0),
        .d0_r         (d0_r),
        .d0_g         (d0_g),
        .d0_b         (d0_b),
        .d0_hsync     (d0_hs),
        .d0_vsync     (d0_vs),
        .d0_de        (d0_de),
        /* verilator lint_off PINCONNECTEMPTY */
        .d0_video_mode (),
        /* verilator lint_on PINCONNECTEMPTY */
        .d1_r         (d1_r),
        .d1_g         (d1_g),
        .d1_b         (d1_b),
        .d1_hsync     (d1_hs),
        .d1_vsync     (d1_vs),
        .d1_de        (d1_de),
        .cpu_halted   (cpu_halted),
        .cpu_pc       (cpu_pc)
    );

    wire _unused_ok = |gpio_out[31:3] | |cpu_pc | usb_host_en | usb_tx_valid | |usb_tx_byte
                    | (BOARD_DZ22 != 0) | eth_rxer;

    // Status LEDs (active high on G2)
    assign led_red      = cpu_halted | gpio_out[0] | !ch_init_done;
    assign led_green    = gpio_out[1];
    assign led_blue     = gpio_out[2];

    // CRITICAL: Keep Marvell 88E1119R out of reset so osc_clk keeps running
    assign eth_rst_n    = 1'b1;
    assign eth_txer     = 1'b0;

    assign usb_reset    = usb_phy_rst;
    assign uhub_reset_n = soc_uhub_reset_n && ulpi_pll_locked;
    assign audio_scl    = audio_scl_o;
    assign audio_sda    = audio_sda_o;

    assign dvi0_hsync   = d0_hs;
    assign dvi0_vsync   = d0_vs;
    assign dvi0_de      = d0_de;
    assign dvi0_reset_n = pll_locked;

    assign dvi1_hsync   = d1_hs;
    assign dvi1_vsync   = d1_vs;
    assign dvi1_de      = d1_de;
    assign dvi1_reset_n = pll_locked;

endmodule
