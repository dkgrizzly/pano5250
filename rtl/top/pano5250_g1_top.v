// SPDX-License-Identifier: MIT
// Pano5250 — Single-head top-level wrapper for Pano Logic G1 (XC3S1600E-5FGG320C)
//
// Target profile (36 / 36 BRAMs on XC3S1600E):
//   - Single-head VGA 1280x960@60Hz (NUM_HEADS = 1, VGA_1280X960 = 1, TI THS8135)
//   - IDT ICS307M-02LF pixel clock synthesizer (24.000 MHz -> 108.000 MHz)
//   - 10/100 MII Ethernet + MDIO (USE_GMII_ETH = 1, Micrel KSZ8721BL)
//   - Software TLS fallback (ENABLE_CRYPTO = 0)
//   - 56 KB split BRAM SRAM (32 KB + 16 KB + 8 KB) + 4 KB .rodata ROM

module pano5250_g1_top #(
    parameter BOOT_HEX     = "build/fw_g1_live.hex",
    parameter BOOT_HI_HEX  = "build/fw_g1_live_hi.hex",
    parameter BOOT_ROM_HEX = "build/fw_g1_live_rom.hex",
    parameter FONT_HEX     = "build/font_8x16.hex"
) (
    input  wire        osc_clk,
    input  wire        button,      // active high on G1 (0 = idle, 1 = pressed)
    output wire        led_red,     // active low on G1
    output wire        led_green,
    output wire        led_blue,

    output wire        uart_txd,
    input  wire        uart_rxd,

    output wire        spi_cs_n,
    output wire        spi_clk,
    output wire        spi_mosi,
    input  wire        spi_miso,

    // IDT ICS307M-02LF pixel clock synthesizer
    output wire        idt_iclk,
    output wire        idt_sclk,
    output wire        idt_data,
    output wire        idt_strobe,
    input  wire        idt_clk1,

    // USB host controller (NXP ISP1760BE) and hub (SMSC USB2513)
    output wire        usb_cs_n,
    output wire        usb_rd_n,
    output wire        usb_wr_n,
    input  wire        usb_irq,
    output wire        usb_reset_n,
    output wire        usb_clkin,
    output wire [16:0] usb_a, // usb_a[16:0] maps to ISP1760BE A[17:1]
    inout  wire [15:0] usb_d,
    output wire        uhub_clkin,
    inout  wire        uhub_sda,
    inout  wire        uhub_scl,
    output wire        uhub_reset_n,
    input  wire        uhub_hs_ind,

    // Ethernet PHY (Micrel KSZ8721BL 10/100 MII + MDIO)
    output wire        eth_refclk,
    output wire        eth_rst_n,
    output wire        eth_mdc,
    inout  wire        eth_mdio,
    input  wire        eth_txc,
    output wire        eth_txen,
    output wire [3:0]  eth_txd,
    output wire        eth_txer,
    input  wire        eth_rxc,
    input  wire        eth_rxdv,
    input  wire [3:0]  eth_rxd,

    // Audio codec (WM8750)
    output wire        audio_bclk,
    output wire        audio_daclrc,
    output wire        audio_dacdat,
    output wire        audio_scl,
    output wire        audio_sda,

    // Mobile LPDDR SDRAM (MT46H8M32LFB5-6, 32 MB)
    output wire        lpddr_ck_p,
    output wire        lpddr_ck_n,
    output wire        lpddr_cke,
    output wire        lpddr_ras_n,
    output wire        lpddr_cas_n,
    output wire        lpddr_we_n,
    output wire [1:0]  lpddr_ba,
    output wire [11:0] lpddr_a,
    output wire [3:0]  lpddr_dm,
    inout  wire [31:0] lpddr_dq,
    inout  wire [3:0]  lpddr_dqs,

    // VGA DAC output (TI THS8135)
    output wire        vga_clk,
    output wire        vga_blank_n,
    output wire        vga_hsync,
    output wire        vga_vsync,
    output wire [7:0]  vga_r,
    output wire [7:0]  vga_g,
    output wire [7:0]  vga_b
);

    wire        sys_clk, clk_50, clk_100, pix_clk, dcm_locked, usb_dcm_locked, clk100_hb;
    wire        eth_rx_clk, eth_tx_clk, eth_txen_soc;
    wire        eth_mdio_o, eth_mdio_oe, eth_mdio_i;
    wire        idt_sclk_r, idt_data_r, idt_strobe_r, idt_done, pix_clk_sel;
    wire [1:0]  d0_video_mode;
    wire [15:0] pix_ticks;
    wire        soc_uart_txd, soc_uart_rxd;
    wire [7:0]  eth_txd8;
    wire [15:0] usb_d_o, usb_d_i;
    wire        usb_d_oe, uhub_scl_oe_n, uhub_scl_i, uhub_sda_oe_n, uhub_sda_i;

    assign usb_reset_n  = gpio_out[4];
    assign uhub_reset_n = gpio_out[5];

    // SoC power-on reset synchronized to sys_clk (button on R7 rests HIGH on G1)
    wire      btn_pressed = ~button;
    reg [7:0] por_cnt = 8'd0;
    wire      rst = !dcm_locked || !(&por_cnt);
    always @(posedge sys_clk) begin
        if (!dcm_locked)
            por_cnt <= 8'd0;
        else if (!(&por_cnt))
            por_cnt <= por_cnt + 8'd1;
    end

    g1_clk_vga u_clk_vga (
        .osc_clk        (osc_clk),
        .rst            (rst),
        .sys_clk        (sys_clk),
        .clk_50_o       (clk_50),
        .clk_100_o      (clk_100),
        .pix_clk        (pix_clk),
        .dcm_locked     (dcm_locked),
        .usb_dcm_locked (usb_dcm_locked),
        .clk100_hb      (clk100_hb),
        .pix_clk_sel    (pix_clk_sel),
        .idt_sclk_i     (idt_sclk_r),
        .idt_data_i     (idt_data_r),
        .idt_strobe_i   (idt_strobe_r),
        .idt_sclk       (idt_sclk),
        .idt_data       (idt_data),
        .idt_strobe     (idt_strobe),
        .idt_iclk       (idt_iclk),
        .idt_clk1       (idt_clk1),
        .uart_txd_i     (soc_uart_txd),
        .uart_txd       (uart_txd),
        .uart_rxd       (uart_rxd),
        .uart_rxd_o     (soc_uart_rxd),
        .vga_clk        (vga_clk),
        .eth_refclk     (eth_refclk),
        .eth_rxc        (eth_rxc),
        .eth_txc        (eth_txc),
        .eth_rx_clk     (eth_rx_clk),
        .eth_tx_clk     (eth_tx_clk),
        .eth_txen_i     (eth_txen_soc),
        .eth_txd_i      (eth_txd8[3:0]),
        .eth_txen       (eth_txen),
        .eth_txd        (eth_txd),
        .eth_mdio_o     (eth_mdio_o),
        .eth_mdio_oe    (eth_mdio_oe),
        .eth_mdio_i     (eth_mdio_i),
        .eth_mdio       (eth_mdio),
        .uhub_clkin     (uhub_clkin),
        .usb_clkin      (usb_clkin),
        .usb_d_o        (usb_d_o),
        .usb_d_oe       (usb_d_oe),
        .usb_d_i        (usb_d_i),
        .usb_d          (usb_d),
        .uhub_scl_oe_n  (uhub_scl_oe_n),
        .uhub_scl_i     (uhub_scl_i),
        .uhub_scl       (uhub_scl),
        .uhub_sda_oe_n  (uhub_sda_oe_n),
        .uhub_sda_i     (uhub_sda_i),
        .uhub_sda       (uhub_sda)
    );

    // Autonomous IDT ICS307M-02LF configuration with runtime multi-mode switching
    g1_ics307_cfg u_ics307 (
        .clk        (sys_clk),
        .rst        (rst),
        .usb_locked (usb_dcm_locked),
        .pix_clk    (pix_clk),
        .video_mode (d0_video_mode),
        .pix_sel    (pix_clk_sel),
        .sclk_r     (idt_sclk_r),
        .data_r     (idt_data_r),
        .strobe_r   (idt_strobe_r),
        .cfg_done   (idt_done),
        .pix_ticks  (pix_ticks)
    );

    // Hold KSZ8721BL hardware reset low for ~42 ms (2^20 / 25 MHz) after power-on
    reg [19:0] eth_rst_cnt = 20'd0;
    always @(posedge sys_clk) begin
        if (!dcm_locked)
            eth_rst_cnt <= 20'd0;
        else if (!(&eth_rst_cnt))
            eth_rst_cnt <= eth_rst_cnt + 20'd1;
    end
    assign eth_rst_n = dcm_locked && (&eth_rst_cnt);

    wire [31:0] gpio_out;
    wire [7:0]  d1_r, d1_g, d1_b;
    wire        d1_hs, d1_vs, d1_de;
    wire        cpu_halted;
    wire [31:0] cpu_pc;
    wire        usb_host_en, usb_phy_rst, usb_tx_valid;
    wire [7:0]  usb_tx_byte;
    wire        audio_scl_o, audio_sda_o;

    wire eth_mii_mode_nc;
    wire uhub_reset_n_nc, ulpi_stp_nc, ulpi_data_t_nc;
    wire [7:0] ulpi_data_o_nc;

    // 32 MB Mobile LPDDR controller (MT46H8M32LFB5-6 @ 50 MHz DDR / 25 MHz bus)
    wire        lpddr_init_done, lpddr_req, lpddr_we, lpddr_rvalid, lpddr_ready;
    wire [2:0]  lpddr_rd_tap;
    wire [24:2] lpddr_addr;
    wire [31:0] lpddr_wdata, lpddr_rdata;
    wire [3:0]  lpddr_wstrb;

    lpddr_ctrl #(
        .SIM_FAST_INIT (0),
        .ASYNC_BUS_CLK (0)
    ) u_lpddr (
        .clk_25        (sys_clk),
        .rst_n         (!rst),
        .clk_100       (clk_100),
        .clk_50        (clk_50),
        .rd_tap        (lpddr_rd_tap),
        .mem_init_done (lpddr_init_done),
        .mem_req       (lpddr_req),
        .mem_we        (lpddr_we),
        .mem_burst     (1'b0),
        .mem_addr      (lpddr_addr),
        .mem_wdata     (lpddr_wdata),
        .mem_wstrb     (lpddr_wstrb),
        .mem_rdata     (lpddr_rdata),
        .mem_rvalid    (lpddr_rvalid),
        .mem_ready     (lpddr_ready),
        .lpddr_ck_p    (lpddr_ck_p),
        .lpddr_ck_n    (lpddr_ck_n),
        .lpddr_cke     (lpddr_cke),
        .lpddr_ras_n   (lpddr_ras_n),
        .lpddr_cas_n   (lpddr_cas_n),
        .lpddr_we_n    (lpddr_we_n),
        .lpddr_ba      (lpddr_ba),
        .lpddr_a       (lpddr_a),
        .lpddr_dm      (lpddr_dm),
        .lpddr_dq      (lpddr_dq),
        .lpddr_dqs     (lpddr_dqs)
    );

    pano5250_soc #(
        .BOOT_HEX        (BOOT_HEX),
        .BOOT_HI_HEX     (BOOT_HI_HEX),
        .BOOT_ROM_HEX    (BOOT_ROM_HEX),
        .FONT_HEX        (FONT_HEX),
        .SRAM_WORDS      (8192),
        .SRAM_AW         (13),
        .SRAM_HI_WORDS   (4096),
        .SRAM_HI_AW      (12),
        .SRAM_TOP_WORDS  (0),
        .SRAM_TOP_AW     (1),
        .ROM_EX_WORDS    (2048),
        .ROM_EX_AW       (11),
        .CELL_AW         (12),
        .NUM_HEADS       (1),
        .ENABLE_CRYPTO   (0),
        .USE_GMII_ETH    (1),
        .USE_ULPI_USB    (0),
        .USE_ISP1760_USB (1),
        .ENABLE_LPDDR    (1),
        .VGA_640X480        (0),
        .VGA_1280X960       (1),
        .ENABLE_MULTI_VMODE (1),
        .UART_DIV           (16'd217),
        .AUDIO_DIV       (16'd8)
    ) u_soc (
        .clk             (sys_clk),
        .pix_clk         (pix_clk),
        .pix_clk_ready   (idt_done),
        .rst             (rst),
        .uart_txd        (soc_uart_txd),
        .uart_rxd        (soc_uart_rxd),
        .spi_cs_n        (spi_cs_n),
        .spi_clk         (spi_clk),
        .spi_mosi        (spi_mosi),
        .spi_miso        (spi_miso),
        .gpio_out        (gpio_out),
        .gpio_in         ({14'd0, idt_done, pix_ticks, btn_pressed}),
        .audio_bclk      (audio_bclk),
        .audio_daclrc    (audio_daclrc),
        .audio_dacdat    (audio_dacdat),
        .audio_scl_o     (audio_scl_o),
        .audio_sda_o     (audio_sda_o),
        .audio_scl_i     (1'b1),
        .audio_sda_i     (1'b1),
        .usb_host_en     (usb_host_en),
        .usb_phy_rst     (usb_phy_rst),
        .uhub_reset_n    (uhub_reset_n_nc),
        .usb_irq_i       (usb_irq),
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
        .usb_dcm_locked  (usb_dcm_locked),
        .usb_cs_n        (usb_cs_n),
        .usb_rd_n        (usb_rd_n),
        .usb_wr_n        (usb_wr_n),
        .usb_a           (usb_a),
        .usb_d_o         (usb_d_o),
        .usb_d_i         (usb_d_i),
        .usb_d_oe        (usb_d_oe),
        .uhub_hs_ind     (uhub_hs_ind),
        .uhub_scl_oe_n   (uhub_scl_oe_n),
        .uhub_scl_i      (uhub_scl_i),
        .uhub_sda_oe_n   (uhub_sda_oe_n),
        .uhub_sda_i      (uhub_sda_i),
        .eth_tx_clk      (eth_tx_clk),
        .eth_rx_clk      (eth_rx_clk),
        .eth_mii_mode    (eth_mii_mode_nc),
        .eth_tx_en       (eth_txen_soc),
        .eth_txd         (eth_txd8),
        .eth_rx_dv       (eth_rxdv),
        .eth_rxd         ({4'd0, eth_rxd}),
        .eth_mdc         (eth_mdc),
        .eth_mdio_o      (eth_mdio_o),
        .eth_mdio_oe     (eth_mdio_oe),
        .eth_mdio_i      (eth_mdio_i),
        .lpddr_init_done (lpddr_init_done),
        .lpddr_rd_tap    (lpddr_rd_tap),
        .lpddr_req       (lpddr_req),
        .lpddr_we        (lpddr_we),
        .lpddr_addr      (lpddr_addr),
        .lpddr_wdata     (lpddr_wdata),
        .lpddr_wstrb     (lpddr_wstrb),
        .lpddr_rdata     (lpddr_rdata),
        .lpddr_rvalid    (lpddr_rvalid),
        .lpddr_ready     (lpddr_ready),
        .d0_r            (vga_r),
        .d0_g            (vga_g),
        .d0_b            (vga_b),
        .d0_hsync        (vga_hsync),
        .d0_vsync        (vga_vsync),
        .d0_de           (vga_blank_n),
        .d0_video_mode   (d0_video_mode),
        .d1_r            (d1_r),
        .d1_g            (d1_g),
        .d1_b            (d1_b),
        .d1_hsync        (d1_hs),
        .d1_vsync        (d1_vs),
        .d1_de           (d1_de),
        .cpu_halted      (cpu_halted),
        .cpu_pc          (cpu_pc)
    );

    wire _unused_ok = |gpio_out[31:6] | gpio_out[3] | |cpu_pc | |eth_txd8[7:4]
                    | eth_mii_mode_nc
                    | uhub_reset_n_nc | ulpi_stp_nc | ulpi_data_t_nc | |ulpi_data_o_nc
                    | |d1_r | |d1_g | |d1_b | d1_hs | d1_vs | d1_de
                    | usb_host_en | usb_phy_rst | usb_tx_valid | |usb_tx_byte;

    // G1 LEDs are active low
    assign led_red   = ~(cpu_halted | gpio_out[0] | clk100_hb);
    assign led_green = ~(gpio_out[1] | idt_done);
    assign led_blue  = ~gpio_out[2];

    assign eth_txer  = 1'b0;
    assign audio_scl = audio_scl_o;
    assign audio_sda = audio_sda_o;

endmodule
