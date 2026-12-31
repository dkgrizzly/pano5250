// SPDX-License-Identifier: MIT
// Pano5250 — Trimmed top-level wrapper for Pano Logic G1 (XC3S1600E-5FGG320C)
//
// Trimmed profile for 36 BRAM / ~14.7K LUT4 budget:
//   - Single-head VGA (NUM_HEADS = 1)
//   - Software TLS fallback (ENABLE_CRYPTO = 0)
//   - 8 KB BRAM SRAM (SRAM_WORDS = 2048)

module pano5250_g1_top #(
    parameter BOOT_HEX = "build/fw_m1.hex",
    parameter FONT_HEX = "build/font_8x16.hex"
) (
    input  wire        osc_clk,
    input  wire        button,      // active high on G1
    output wire        led_red,     // active low on G1
    output wire        led_green,
    output wire        led_blue,

    output wire        uart_txd,
    input  wire        uart_rxd,

    output wire        spi_cs_n,
    output wire        spi_clk,
    output wire        spi_mosi,
    input  wire        spi_miso,

    // Ethernet PHY (Micrel KSZ8721BL 4-bit MII adapter)
    output wire        eth_rst_n,
    output wire        eth_txen,
    output wire [3:0]  eth_txd,
    input  wire        eth_rxdv,
    input  wire [3:0]  eth_rxd,

    // Audio codec (WM8750)
    output wire        audio_bclk,
    output wire        audio_daclrc,
    output wire        audio_dacdat,
    output wire        audio_scl,
    output wire        audio_sda,

    // VGA DAC output (THS8135)
    output wire        vga_clk,
    output wire        vga_blank_n,
    output wire        vga_hsync,
    output wire        vga_vsync,
    output wire [7:0]  vga_r,
    output wire [7:0]  vga_g,
    output wire [7:0]  vga_b
);

    reg [7:0] por_cnt = 8'd0;
    wire      rst = !(&por_cnt) || button;
    always @(posedge osc_clk) begin
        if (button) por_cnt <= 8'd0;
        else if (!(&por_cnt)) por_cnt <= por_cnt + 8'd1;
    end

    wire [31:0] gpio_out;
    wire [7:0]  eth_txd8;
    wire [7:0]  d1_r, d1_g, d1_b;
    wire        d1_hs, d1_vs, d1_de;
    wire        cpu_halted;
    wire [31:0] cpu_pc;
    wire        usb_host_en, usb_phy_rst, usb_tx_valid;
    wire [7:0]  usb_tx_byte;
    wire        audio_scl_o, audio_sda_o;

    wire eth_mii_mode_nc, eth_mdc_nc, eth_mdio_o_nc, eth_mdio_oe_nc;
    wire uhub_reset_n_nc, ulpi_stp_nc, ulpi_data_t_nc;
    wire [7:0] ulpi_data_o_nc;

    pano5250_soc #(
        .BOOT_HEX      (BOOT_HEX),
        .FONT_HEX      (FONT_HEX),
        .SRAM_WORDS    (2048),
        .SRAM_AW       (11),
        .NUM_HEADS     (1),
        .ENABLE_CRYPTO (0),
        .UART_DIV      (16'd868),
        .AUDIO_DIV     (16'd32)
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
        .usb_host_en     (usb_host_en),
        .usb_phy_rst     (usb_phy_rst),
        .uhub_reset_n    (uhub_reset_n_nc),
        .usb_irq_i       (1'b0),
        .usb_tx_byte     (usb_tx_byte),
        .usb_tx_valid    (usb_tx_valid),
        .usb_rx_byte     (8'd0),
        .usb_rx_valid    (1'b0),
        .ulpi_clk        (1'b0),
        .ulpi_pll_locked (1'b0),
        .ulpi_dir        (1'b0),
        .ulpi_nxt        (1'b0),
        .ulpi_stp        (ulpi_stp_nc),
        .ulpi_data_o     (ulpi_data_o_nc),
        .ulpi_data_i     (8'd0),
        .ulpi_data_t     (ulpi_data_t_nc),
        .eth_tx_clk   (1'b0),
        .eth_rx_clk   (1'b0),
        .eth_mii_mode (eth_mii_mode_nc),
        .eth_tx_en    (eth_txen),
        .eth_txd      (eth_txd8),
        .eth_rx_dv    (eth_rxdv),
        .eth_rxd      ({4'd0, eth_rxd}),
        .eth_mdc      (eth_mdc_nc),
        .eth_mdio_o   (eth_mdio_o_nc),
        .eth_mdio_oe  (eth_mdio_oe_nc),
        .eth_mdio_i   (1'b1),
        .d0_r         (vga_r),
        .d0_g         (vga_g),
        .d0_b         (vga_b),
        .d0_hsync     (vga_hsync),
        .d0_vsync     (vga_vsync),
        .d0_de        (vga_blank_n),
        .d1_r         (d1_r),
        .d1_g         (d1_g),
        .d1_b         (d1_b),
        .d1_hsync     (d1_hs),
        .d1_vsync     (d1_vs),
        .d1_de        (d1_de),
        .cpu_halted   (cpu_halted),
        .cpu_pc       (cpu_pc)
    );

    wire _unused_ok = |gpio_out[31:3] | |cpu_pc | |eth_txd8[7:4]
                    | eth_mii_mode_nc | eth_mdc_nc | eth_mdio_o_nc | eth_mdio_oe_nc
                    | uhub_reset_n_nc | ulpi_stp_nc | ulpi_data_t_nc | |ulpi_data_o_nc
                    | |d1_r | |d1_g | |d1_b | d1_hs | d1_vs | d1_de
                    | usb_host_en | usb_phy_rst | usb_tx_valid | |usb_tx_byte;

    // G1 LEDs are active low
    assign led_red   = ~(cpu_halted | gpio_out[0]);
    assign led_green = ~(gpio_out[1] | !rst);
    assign led_blue  = ~gpio_out[2];

    assign eth_rst_n = !rst;
    assign eth_txd   = eth_txd8[3:0];
    assign audio_scl = audio_scl_o;
    assign audio_sda = audio_sda_o;
    assign vga_clk   = osc_clk;

endmodule
