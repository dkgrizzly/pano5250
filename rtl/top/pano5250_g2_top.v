// SPDX-License-Identifier: MIT
// Pano5250 — Top-level wrapper for Pano Logic G2 Rev A/B, G2 Rev C, and DZ22-2
//
// Parameters:
//   BOARD_DZ22 = 0: G2 Rev A/B (XC6SLX150) & G2 Rev C (XC6SLX100), dual DVI
//   BOARD_DZ22 = 1: Fujitsu DZ22-2 (XC6SLX150), native 1680x1050 LCD

module pano5250_g2_top #(
    parameter BOOT_HEX   = "build/fw_m1.hex",
    parameter FONT_HEX   = "build/font_8x16.hex",
    parameter BOARD_DZ22 = 0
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

    // Ethernet PHY (Marvell 88E1119R GMII byte stream)
    output wire        eth_rst_n,
    output wire        eth_txen,
    output wire [7:0]  eth_txd,
    input  wire        eth_rxdv,
    input  wire [7:0]  eth_rxd,

    // Audio codec (WM8750)
    output wire        audio_bclk,
    output wire        audio_daclrc,
    output wire        audio_dacdat,
    output wire        audio_scl,
    output wire        audio_sda,

    // USB sideband (ULPI PHY reset / hub reset)
    output wire        usb_reset,
    output wire        uhub_reset_n,

    // Primary DVI0 (CH7301C 12-bit DDR-ready bus driven with upper RGB slices)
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

    // Simple power-on reset counter (extended by active-low button)
    reg [7:0] por_cnt = 8'd0;
    wire      rst = !(&por_cnt) || !button;
    always @(posedge osc_clk) begin
        if (!button) por_cnt <= 8'd0;
        else if (!(&por_cnt)) por_cnt <= por_cnt + 8'd1;
    end

    wire [31:0] gpio_out;
    wire [7:0]  d0_r, d0_g, d0_b, d1_r, d1_g, d1_b;
    wire        d0_hs, d0_vs, d0_de, d1_hs, d1_vs, d1_de;
    wire        cpu_halted;
    wire [31:0] cpu_pc;
    wire        usb_host_en, usb_phy_rst, usb_tx_valid;
    wire [7:0]  usb_tx_byte;
    wire        audio_scl_o, audio_sda_o;

    localparam NUM_HEADS = (BOARD_DZ22 != 0) ? 1 : 2;

    pano5250_soc #(
        .BOOT_HEX      (BOOT_HEX),
        .FONT_HEX      (FONT_HEX),
        .SRAM_WORDS    (4096),
        .SRAM_AW       (12),
        .NUM_HEADS     (NUM_HEADS),
        .ENABLE_CRYPTO (1),
        .UART_DIV      (16'd1085),
        .AUDIO_DIV     (16'd40)
    ) u_soc (
        .clk          (osc_clk),
        .pix_clk      (osc_clk),
        .rst          (rst),
        .uart_txd     (uart_txd),
        .uart_rxd     (uart_rxd),
        .spi_cs_n     (spi_cs_n),
        .spi_clk      (spi_clk),
        .spi_mosi     (spi_mosi),
        .spi_miso     (spi_miso),
        .gpio_out     (gpio_out),
        .gpio_in      ({31'd0, button}),
        .audio_bclk   (audio_bclk),
        .audio_daclrc (audio_daclrc),
        .audio_dacdat (audio_dacdat),
        .audio_scl_o  (audio_scl_o),
        .audio_sda_o  (audio_sda_o),
        .audio_scl_i  (1'b1),
        .audio_sda_i  (1'b1),
        .usb_host_en  (usb_host_en),
        .usb_phy_rst  (usb_phy_rst),
        .usb_irq_i    (1'b0),
        .usb_tx_byte  (usb_tx_byte),
        .usb_tx_valid (usb_tx_valid),
        .usb_rx_byte  (8'd0),
        .usb_rx_valid (1'b0),
        .eth_tx_en    (eth_txen),
        .eth_txd      (eth_txd),
        .eth_rx_dv    (eth_rxdv),
        .eth_rxd      (eth_rxd),
        .d0_r         (d0_r),
        .d0_g         (d0_g),
        .d0_b         (d0_b),
        .d0_hsync     (d0_hs),
        .d0_vsync     (d0_vs),
        .d0_de        (d0_de),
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
                    | |d0_r[3:0] | |d0_g[3:0] | |d0_b[3:0] | |d1_r[3:0] | |d1_g[3:0] | |d1_b[3:0];

    assign led_red      = cpu_halted | gpio_out[0];
    assign led_green    = gpio_out[1] | !rst;
    assign led_blue     = gpio_out[2];

    assign eth_rst_n    = !rst;
    assign usb_reset    = usb_phy_rst;
    assign uhub_reset_n = !rst;
    assign audio_scl    = audio_scl_o;
    assign audio_sda    = audio_sda_o;

    // CH7301C 12-bit video bus (placeholder SDR packing; DDR2/PLL added on hardware bring-up)
    assign dvi0_data    = {d0_r[7:4], d0_g[7:4], d0_b[7:4]};
    assign dvi0_clk_p   = osc_clk;
    assign dvi0_clk_n   = ~osc_clk;
    assign dvi0_hsync   = d0_hs;
    assign dvi0_vsync   = d0_vs;
    assign dvi0_de      = d0_de;
    assign dvi0_reset_n = !rst;

    assign dvi1_data    = {d1_r[7:4], d1_g[7:4], d1_b[7:4]};
    assign dvi1_clk_p   = osc_clk;
    assign dvi1_hsync   = d1_hs;
    assign dvi1_vsync   = d1_vs;
    assign dvi1_de      = d1_de;
    assign dvi1_reset_n = !rst;

endmodule
