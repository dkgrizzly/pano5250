// SPDX-License-Identifier: MIT
// Pano5250 — Clean-room RV32IM SoC (M1 base: CPU, SRAM, UART, SPI, Timer, Display)
//
// Memory map:
//   0x0000_0000 .. SRAM_BYTES-1   Synchronous BRAM SRAM (boot code + data)
//   0x1000_0000 .. 0x1000_5FFF    Display Head 0 CSRs (+0x0000) & Cell RAM (+0x2000)
//   0x1001_0000 .. 0x1001_5FFF    Display Head 1 (when NUM_HEADS == 2)
//   0x2000_0000 .. 0x2000_000F    UART
//   0x2000_1000 .. 0x2000_100F    SPI master
//   0x2000_2000 .. 0x2000_200F    Timer and GPIO

module pano5250_soc #(
    parameter        BOOT_HEX       = "build/fw_m1.hex",
    parameter        BOOT_HI_HEX    = "",
    parameter        BOOT_TOP_HEX   = "",
    parameter        BOOT_ROM_HEX   = "",
    parameter        FONT_HEX       = "build/font_8x16.hex",
    parameter        SRAM_WORDS     = 4096,   // 16 KB (G2) or 8192 = 32 KB (G1)
    parameter        SRAM_AW        = 12,     // log2(SRAM_WORDS)
    parameter        SRAM_HI_WORDS  = 0,      // optional upper SRAM bank (G1: 4096 = 16 KB)
    parameter        SRAM_HI_AW     = 12,     // log2(SRAM_HI_WORDS)
    parameter        SRAM_TOP_WORDS = 0,      // optional top SRAM bank at 0xC000 (G1: 2048 = 8 KB)
    parameter        SRAM_TOP_AW    = 11,     // log2(SRAM_TOP_WORDS)
    parameter        ROM_EX_WORDS   = 0,      // optional read-only ROM bank at 0x10000 (G1: 1024 = 4 KB)
    parameter        ROM_EX_AW      = 10,     // log2(ROM_EX_WORDS)
    parameter        CELL_AW       = 12,     // log2(cell_ram depth): 12=4096, 11=2048
    parameter        NUM_HEADS     = 2,
    parameter        ENABLE_CRYPTO = 1,
    parameter        USE_GMII_ETH    = 0,
    parameter        USE_ULPI_USB    = 0,
    parameter        USE_ISP1760_USB = 0,
    parameter        ENABLE_LPDDR    = 0,
    parameter        VGA_640X480     = 0,
    parameter        VGA_1280X960    = 0,
    parameter        ENABLE_MULTI_VMODE = 0,
    parameter [15:0] UART_DIV      = 16'd434,
    parameter [15:0] AUDIO_DIV  = 16'd16
) (
    input  wire        clk,
    input  wire        pix_clk,
    input  wire        pix_clk_ready,
    input  wire        rst,

    // UART
    output wire        uart_txd,
    input  wire        uart_rxd,

    // SPI flash
    output wire        spi_cs_n,
    output wire        spi_clk,
    output wire        spi_mosi,
    input  wire        spi_miso,

    // GPIO
    output wire [31:0] gpio_out,
    input  wire [31:0] gpio_in,

    // Audio I2S & I2C (M2)
    output wire        audio_bclk,
    output wire        audio_daclrc,
    output wire        audio_dacdat,
    output wire        audio_scl_o,
    output wire        audio_sda_o,
    input  wire        audio_scl_i,
    input  wire        audio_sda_i,

    // USB bridge sideband (M3) & ULPI 1.1 PHY interface (H3)
    output wire        usb_host_en,
    output wire        usb_phy_rst,
    output wire        uhub_reset_n,
    input  wire        usb_irq_i,
    output wire [7:0]  usb_tx_byte,
    output wire        usb_tx_valid,
    input  wire [7:0]  usb_rx_byte,
    input  wire        usb_rx_valid,
    input  wire        ulpi_clk,
    input  wire        ulpi_pll_locked,
    input  wire        ulpi_dir,
    input  wire        ulpi_nxt,
    output wire        ulpi_stp,
    output wire [7:0]  ulpi_data_o,
    input  wire [7:0]  ulpi_data_i,
    output wire        ulpi_data_t,

    // NXP ISP1760BE 16-bit async parallel host & SMSC USB2513 I2C (G1)
    input  wire        usb_dcm_locked,
    output wire        usb_cs_n,
    output wire        usb_rd_n,
    output wire        usb_wr_n,
    output wire [17:1] usb_a,
    output wire [15:0] usb_d_o,
    input  wire [15:0] usb_d_i,
    output wire        usb_d_oe,
    input  wire        uhub_hs_ind,
    output wire        uhub_scl_oe_n,
    input  wire        uhub_scl_i,
    output wire        uhub_sda_oe_n,
    input  wire        uhub_sda_i,

    // Ethernet MAC PHY byte stream (M4 / H2)
    input  wire        eth_tx_clk,
    input  wire        eth_rx_clk,
    output wire        eth_mii_mode,
    output wire        eth_tx_en,
    output wire [7:0]  eth_txd,
    input  wire        eth_rx_dv,
    input  wire [7:0]  eth_rxd,
    output wire        eth_mdc,
    output wire        eth_mdio_o,
    output wire        eth_mdio_oe,
    input  wire        eth_mdio_i,

    // Mobile LPDDR slave interface (G1)
    input  wire        lpddr_init_done,
    output wire [2:0]  lpddr_rd_tap,
    output wire        lpddr_req,
    output wire        lpddr_we,
    output wire [24:2] lpddr_addr,
    output wire [31:0] lpddr_wdata,
    output wire [3:0]  lpddr_wstrb,
    input  wire [31:0] lpddr_rdata,
    input  wire        lpddr_rvalid,
    input  wire        lpddr_ready,

    // Display Head 0
    output wire [7:0]  d0_r,
    output wire [7:0]  d0_g,
    output wire [7:0]  d0_b,
    output wire        d0_hsync,
    output wire        d0_vsync,
    output wire        d0_de,
    output wire [1:0]  d0_video_mode,

    // Display Head 1 (unused when NUM_HEADS == 1)
    output wire [7:0]  d1_r,
    output wire [7:0]  d1_g,
    output wire [7:0]  d1_b,
    output wire        d1_hsync,
    output wire        d1_vsync,
    output wire        d1_de,

    // Status
    output wire        cpu_halted,
    output wire [31:0] cpu_pc
);

    // ------------------------------------------------------------------
    // 1. CPU & bus
    // ------------------------------------------------------------------
    wire        mem_valid;
    wire [31:0] mem_addr;
    wire [31:0] mem_wdata;
    wire [3:0]  mem_wstrb;
    reg  [31:0] mem_rdata;
    wire        mem_ready;

    pano5250_rv32im u_cpu (
        .clk       (clk),
        .rst       (rst),
        .mem_valid (mem_valid),
        .mem_addr  (mem_addr),
        .mem_wdata (mem_wdata),
        .mem_wstrb (mem_wstrb),
        .mem_rdata (mem_rdata),
        .mem_ready (mem_ready),
        .halted    (cpu_halted),
        .dbg_pc    (cpu_pc)
    );

    wire bus_we = |mem_wstrb;

    wire sel_sram  = mem_valid && (mem_addr[31:28] == 4'h0);
    wire sel_disp0 = mem_valid && (mem_addr[31:16] == 16'h1000);
    wire sel_disp1 = mem_valid && (mem_addr[31:16] == 16'h1001) && (NUM_HEADS == 2);
    wire sel_uart  = mem_valid && (mem_addr[31:12] == 20'h20000);
    wire sel_spi   = mem_valid && (mem_addr[31:12] == 20'h20001);
    wire sel_timer = mem_valid && (mem_addr[31:12] == 20'h20002);
    wire sel_audio  = mem_valid && (mem_addr[31:12] == 20'h20003);
    wire sel_eth    = mem_valid && (mem_addr[31:12] == 20'h20004);
    wire sel_crypto = mem_valid && (mem_addr[31:12] == 20'h20005) && (ENABLE_CRYPTO == 1);
    wire sel_usb       = mem_valid && (mem_addr[31:12] == 20'h20006);
    wire sel_lpddr_csr = mem_valid && (mem_addr[31:12] == 20'h20007) && (ENABLE_LPDDR == 1);
    wire sel_isp       = mem_valid && (mem_addr[31:20] == 12'h300) && (USE_ISP1760_USB == 1);
    wire sel_lpddr     = mem_valid && (mem_addr[31:25] == 7'b0100000) && (ENABLE_LPDDR == 1);

    // ------------------------------------------------------------------
    // 2. Synchronous BRAM SRAM (4 byte lanes for clean BRAM inference)
    //    Optional upper bank (SRAM_HI_WORDS > 0) gives split 32K+16K = 48K
    // ------------------------------------------------------------------
    wire [31:0] sram_rdata;
    reg         sram_ready_r;

    generate
        if (SRAM_HI_WORDS > 0) begin : gen_sram_split
            reg [31:0] sram    [0:SRAM_WORDS-1];
            reg [31:0] sram_hi [0:SRAM_HI_WORDS-1];
            reg [31:0] sram_lo_rdata;
            reg [31:0] sram_hi_rdata;
            wire [31:0] sram_top_rdata;
            reg [1:0]  sel_sram_bank_r;
            wire [31:0] rom_ex_rdata;

            initial begin
                $readmemh(BOOT_HEX, sram);
                if (BOOT_HI_HEX != "")
                    $readmemh(BOOT_HI_HEX, sram_hi);
            end

            wire sel_sram_lo  = sel_sram && !mem_addr[16] && !mem_addr[SRAM_AW+2];
            wire sel_sram_hi  = sel_sram && !mem_addr[16] &&  mem_addr[SRAM_AW+2] && ((SRAM_TOP_WORDS == 0) || !mem_addr[SRAM_HI_AW+2]);
            wire sel_sram_top = sel_sram && !mem_addr[16] &&  mem_addr[SRAM_AW+2] &&  mem_addr[SRAM_HI_AW+2] && (SRAM_TOP_WORDS > 0);
            wire sel_rom_ex   = sel_sram &&  mem_addr[16] && (ROM_EX_WORDS > 0);
            wire [SRAM_AW-1:0]    sram_waddr    = mem_addr[SRAM_AW+1:2];
            wire [SRAM_HI_AW-1:0] sram_hi_waddr = mem_addr[SRAM_HI_AW+1:2];

            always @(posedge clk) begin
                if (sel_sram_lo) begin
                    if (mem_wstrb[0]) sram[sram_waddr][7:0]   <= mem_wdata[7:0];
                    if (mem_wstrb[1]) sram[sram_waddr][15:8]  <= mem_wdata[15:8];
                    if (mem_wstrb[2]) sram[sram_waddr][23:16] <= mem_wdata[23:16];
                    if (mem_wstrb[3]) sram[sram_waddr][31:24] <= mem_wdata[31:24];
                    sram_lo_rdata <= sram[sram_waddr];
                end
                if (sel_sram_hi) begin
                    if (mem_wstrb[0]) sram_hi[sram_hi_waddr][7:0]   <= mem_wdata[7:0];
                    if (mem_wstrb[1]) sram_hi[sram_hi_waddr][15:8]  <= mem_wdata[15:8];
                    if (mem_wstrb[2]) sram_hi[sram_hi_waddr][23:16] <= mem_wdata[23:16];
                    if (mem_wstrb[3]) sram_hi[sram_hi_waddr][31:24] <= mem_wdata[31:24];
                    sram_hi_rdata <= sram_hi[sram_hi_waddr];
                end
                if (sel_sram)
                    sel_sram_bank_r <= sel_rom_ex ? 2'd2 : sel_sram_top ? 2'd3 : sel_sram_hi ? 2'd1 : 2'd0;
            end

            if (SRAM_TOP_WORDS > 0) begin : gen_sram_top
                reg [31:0] sram_top [0:SRAM_TOP_WORDS-1];
                reg [31:0] sram_top_rdata_r;
                wire [SRAM_TOP_AW-1:0] sram_top_waddr = mem_addr[SRAM_TOP_AW+1:2];
                initial begin
                    if (BOOT_TOP_HEX != "")
                        $readmemh(BOOT_TOP_HEX, sram_top);
                end
                always @(posedge clk) begin
                    if (sel_sram_top) begin
                        if (mem_wstrb[0]) sram_top[sram_top_waddr][7:0]   <= mem_wdata[7:0];
                        if (mem_wstrb[1]) sram_top[sram_top_waddr][15:8]  <= mem_wdata[15:8];
                        if (mem_wstrb[2]) sram_top[sram_top_waddr][23:16] <= mem_wdata[23:16];
                        if (mem_wstrb[3]) sram_top[sram_top_waddr][31:24] <= mem_wdata[31:24];
                        sram_top_rdata_r <= sram_top[sram_top_waddr];
                    end
                end
                assign sram_top_rdata = sram_top_rdata_r;
            end else begin : gen_no_sram_top
                assign sram_top_rdata = 32'd0;
                wire _unused_top = sel_sram_top;
            end

            if (ROM_EX_WORDS > 0) begin : gen_rom_ex
                reg [31:0] rom_ex [0:ROM_EX_WORDS-1];
                reg [31:0] rom_ex_rdata_r;
                initial begin
                    if (BOOT_ROM_HEX != "")
                        $readmemh(BOOT_ROM_HEX, rom_ex);
                end
                always @(posedge clk) begin
                    if (sel_rom_ex)
                        rom_ex_rdata_r <= rom_ex[mem_addr[ROM_EX_AW+1:2]];
                end
                assign rom_ex_rdata = rom_ex_rdata_r;
            end else begin : gen_no_rom_ex
                assign rom_ex_rdata = 32'd0;
                wire _unused_ex = sel_rom_ex;
            end

            assign sram_rdata = (sel_sram_bank_r == 2'd3) ? sram_top_rdata
                              : (sel_sram_bank_r == 2'd2) ? rom_ex_rdata
                              : (sel_sram_bank_r == 2'd1) ? sram_hi_rdata
                                                          : sram_lo_rdata;
        end else begin : gen_sram_single
            reg [31:0] sram [0:SRAM_WORDS-1];
            reg [31:0] sram_lo_rdata;

            initial begin
                $readmemh(BOOT_HEX, sram);
            end

            wire [SRAM_AW-1:0] sram_waddr = mem_addr[SRAM_AW+1:2];

            always @(posedge clk) begin
                if (sel_sram) begin
                    if (mem_wstrb[0]) sram[sram_waddr][7:0]   <= mem_wdata[7:0];
                    if (mem_wstrb[1]) sram[sram_waddr][15:8]  <= mem_wdata[15:8];
                    if (mem_wstrb[2]) sram[sram_waddr][23:16] <= mem_wdata[23:16];
                    if (mem_wstrb[3]) sram[sram_waddr][31:24] <= mem_wdata[31:24];
                    sram_lo_rdata <= sram[sram_waddr];
                end
            end

            assign sram_rdata = sram_lo_rdata;
        end
    endgenerate

    always @(posedge clk) begin
        if (rst)
            sram_ready_r <= 1'b0;
        else
            sram_ready_r <= sel_sram && !sram_ready_r;
    end

    // ------------------------------------------------------------------
    // 3. Peripherals
    // ------------------------------------------------------------------
    wire [31:0] uart_rdata, spi_rdata, timer_rdata, audio_rdata, eth_rdata, crypto_rdata, usb_rdata;
    wire [31:0] isp_rdata;
    wire        isp_ready;

    pano5250_uart #(
        .DEFAULT_DIV (UART_DIV)
    ) u_uart (
        .clk   (clk),
        .rst   (rst),
        .sel   (sel_uart),
        .addr  (mem_addr[3:0]),
        .we    (bus_we),
        .wdata (mem_wdata),
        .rdata (uart_rdata),
        .txd   (uart_txd),
        .rxd   (uart_rxd)
    );

    pano5250_spi u_spi (
        .clk      (clk),
        .rst      (rst),
        .sel      (sel_spi),
        .addr     (mem_addr[3:0]),
        .we       (bus_we),
        .wdata    (mem_wdata),
        .rdata    (spi_rdata),
        .spi_cs_n (spi_cs_n),
        .spi_clk  (spi_clk),
        .spi_mosi (spi_mosi),
        .spi_miso (spi_miso)
    );

    pano5250_timer u_timer (
        .clk      (clk),
        .rst      (rst),
        .sel      (sel_timer),
        .addr     (mem_addr[3:0]),
        .we       (bus_we),
        .wdata    (mem_wdata),
        .rdata    (timer_rdata),
        .gpio_out (gpio_out),
        .gpio_in  (gpio_in)
    );

    pano5250_audio #(
        .BCLK_DIV (AUDIO_DIV)
    ) u_audio (
        .clk        (clk),
        .rst        (rst),
        .sel        (sel_audio),
        .addr       (mem_addr[3:0]),
        .we         (bus_we),
        .wdata      (mem_wdata),
        .rdata      (audio_rdata),
        .i2s_bclk   (audio_bclk),
        .i2s_daclrc (audio_daclrc),
        .i2s_dacdat (audio_dacdat),
        .i2c_scl_o  (audio_scl_o),
        .i2c_sda_o  (audio_sda_o),
        .i2c_scl_i  (audio_scl_i),
        .i2c_sda_i  (audio_sda_i)
    );

    generate
        if (USE_GMII_ETH == 1) begin : gen_eth_gmii
            pano5250_eth_gmii u_eth_gmii (
                .clk        (clk),
                .rst        (rst),
                .sel        (sel_eth),
                .addr       (mem_addr[5:0]),
                .we         (bus_we),
                .wdata      (mem_wdata),
                .rdata      (eth_rdata),
                .eth_tx_clk (eth_tx_clk),
                .eth_rx_clk (eth_rx_clk),
                .mii_mode   (eth_mii_mode),
                .tx_en      (eth_tx_en),
                .txd        (eth_txd),
                .rx_dv      (eth_rx_dv),
                .rxd        (eth_rxd),
                .mdc        (eth_mdc),
                .mdio_o     (eth_mdio_o),
                .mdio_oe    (eth_mdio_oe),
                .mdio_i     (eth_mdio_i)
            );
        end else begin : gen_eth_simple
            pano5250_eth_mac u_eth (
                .clk   (clk),
                .rst   (rst),
                .sel   (sel_eth),
                .addr  (mem_addr[4:0]),
                .we    (bus_we),
                .wdata (mem_wdata),
                .rdata (eth_rdata),
                .tx_en (eth_tx_en),
                .txd   (eth_txd),
                .rx_dv (eth_rx_dv),
                .rxd   (eth_rxd)
            );
            assign eth_mii_mode = 1'b0;
            assign eth_mdc      = 1'b0;
            assign eth_mdio_o   = 1'b0;
            assign eth_mdio_oe  = 1'b0;
            wire _unused_gmii_i = eth_tx_clk | eth_rx_clk | eth_mdio_i;
        end
    endgenerate

    generate
        if (ENABLE_CRYPTO == 1) begin : gen_crypto
            pano5250_crypto_mmio u_crypto (
                .clk   (clk),
                .rst   (rst),
                .sel   (sel_crypto),
                .addr  (mem_addr[7:0]),
                .we    (bus_we),
                .wdata (mem_wdata),
                .rdata (crypto_rdata)
            );
        end else begin : gen_no_crypto
            assign crypto_rdata = 32'd0;
        end
    endgenerate

    generate
        if (USE_ULPI_USB == 1) begin : gen_usb_ulpi
            pano5250_ulpi_host u_ulpi (
                .clk             (clk),
                .rst             (rst),
                .sel             (sel_usb),
                .addr            (mem_addr[5:0]),
                .we              (bus_we),
                .wdata           (mem_wdata),
                .rdata           (usb_rdata),
                .usb_phy_rst     (usb_phy_rst),
                .uhub_reset_n    (uhub_reset_n),
                .ulpi_pll_locked (ulpi_pll_locked),
                .ulpi_clk        (ulpi_clk),
                .ulpi_dir        (ulpi_dir),
                .ulpi_nxt        (ulpi_nxt),
                .ulpi_stp        (ulpi_stp),
                .ulpi_data_o     (ulpi_data_o),
                .ulpi_data_i     (ulpi_data_i),
                .ulpi_data_t     (ulpi_data_t)
            );
            assign usb_host_en  = uhub_reset_n;
            assign usb_tx_byte  = 8'd0;
            assign usb_tx_valid = 1'b0;
            wire _unused_usb_b  = usb_irq_i | |usb_rx_byte | usb_rx_valid;
        end else begin : gen_usb_bridge
            pano5250_usb_bridge u_usb (
                .clk          (clk),
                .rst          (rst),
                .sel          (sel_usb),
                .addr         (mem_addr[3:0]),
                .we           (bus_we),
                .wdata        (mem_wdata),
                .rdata        (usb_rdata),
                .usb_host_en  (usb_host_en),
                .usb_phy_rst  (usb_phy_rst),
                .usb_irq_i    (usb_irq_i),
                .usb_tx_byte  (usb_tx_byte),
                .usb_tx_valid (usb_tx_valid),
                .usb_rx_byte  (usb_rx_byte),
                .usb_rx_valid (usb_rx_valid)
            );
            assign uhub_reset_n = !rst;
            assign ulpi_stp     = 1'b0;
            assign ulpi_data_o  = 8'd0;
            assign ulpi_data_t  = 1'b1;
            wire _unused_ulpi_i = ulpi_clk | ulpi_pll_locked | ulpi_dir | ulpi_nxt | |ulpi_data_i;
        end
    endgenerate

    // ------------------------------------------------------------------
    // 4. Display Head 0 CSRs and Engine
    // ------------------------------------------------------------------
    reg [31:0] d0_ctrl;
    reg [31:0] d0_cursor;
    reg [31:0] d0_split;
    reg [31:0] d0_mouse;
    wire       d0_ft;

    wire d0_is_cell = sel_disp0 && (mem_addr[15:14] != 2'b00);
    wire d0_is_csr  = sel_disp0 && (mem_addr[15:14] == 2'b00);
    assign d0_video_mode = d0_ctrl[11:10];

    always @(posedge clk) begin
        if (rst) begin
            d0_ctrl   <= 32'h0000_00A0; // oia_rule_en=1, cursor_en=1
            d0_cursor <= 32'd0;
            d0_split  <= 32'd12;
            d0_mouse  <= 32'd0;
        end else if (d0_is_csr && bus_we) begin
            case (mem_addr[4:2])
                3'd0: d0_ctrl   <= mem_wdata;
                3'd1: d0_cursor <= mem_wdata;
                3'd2: d0_split  <= mem_wdata;
                3'd4: d0_mouse  <= mem_wdata;
                default: ;
            endcase
        end
    end

    // Synchronize system reset and pixel-clock ready into the pixel clock domain
    wire pix_rst_in = rst || !pix_clk_ready;
    /* verilator lint_off SYNCASYNCNET */
    (* ASYNC_REG = "TRUE" *) reg [1:0] pix_rst_sync;
    initial pix_rst_sync = 2'b11;
    always @(posedge pix_clk or posedge pix_rst_in) begin
        if (pix_rst_in) pix_rst_sync <= 2'b11;
        else            pix_rst_sync <= {pix_rst_sync[0], 1'b0};
    end
    /* verilator lint_on SYNCASYNCNET */
    wire pix_rst = pix_rst_sync[1];

    pano5250_display #(
        .FONT_HEX           (FONT_HEX),
        .VGA_640X480        (VGA_640X480),
        .VGA_1280X960       (VGA_1280X960),
        .ENABLE_MULTI_VMODE (ENABLE_MULTI_VMODE),
        .CELL_AW            (CELL_AW)
    ) u_disp0 (
        .pix_clk      (pix_clk),
        .rst          (pix_rst),
        .wr_clk       (clk),
        .wr_en        (d0_is_cell && bus_we),
        .wr_addr      (mem_addr[13:2]),
        .wr_data      (mem_wdata[15:0]),
        .mode_timing  (d0_ctrl[0]),
        .video_mode   (d0_ctrl[11:10]),
        .mode_132     (d0_ctrl[1]),
        .palette_sel  (d0_ctrl[3:2]),
        .scanline_en  (d0_ctrl[4]),
        .oia_rule_en  (d0_ctrl[5]),
        .split_en     (d0_ctrl[6]),
        .split_row    (d0_split[4:0]),
        .cursor_en    (d0_ctrl[7]),
        .cursor_block (d0_ctrl[8]),
        .cursor_blink (d0_ctrl[9]),
        .cursor_row   (d0_cursor[4:0]),
        .cursor_col   (d0_cursor[15:8]),
        .mouse_en     (d0_mouse[16]),
        .mouse_row    (d0_mouse[4:0]),
        .mouse_col    (d0_mouse[15:8]),
        .rgb_r        (d0_r),
        .rgb_g        (d0_g),
        .rgb_b        (d0_b),
        .hsync_out    (d0_hsync),
        .vsync_out    (d0_vsync),
        .de_out       (d0_de),
        .frame_tick   (d0_ft)
    );

    reg [31:0] d1_ctrl;
    reg [31:0] d1_cursor;
    reg [31:0] d1_split;
    reg [31:0] d1_mouse;

    generate
        if (NUM_HEADS == 2) begin : gen_head1
            wire d1_ft;
            wire d1_is_cell = sel_disp1 && (mem_addr[15:14] != 2'b00);
            wire d1_is_csr  = sel_disp1 && (mem_addr[15:14] == 2'b00);

            always @(posedge clk) begin
                if (rst) begin
                    d1_ctrl   <= 32'h0000_00A0;
                    d1_cursor <= 32'd0;
                    d1_split  <= 32'd12;
                    d1_mouse  <= 32'd0;
                end else if (d1_is_csr && bus_we) begin
                    case (mem_addr[4:2])
                        3'd0: d1_ctrl   <= mem_wdata;
                        3'd1: d1_cursor <= mem_wdata;
                        3'd2: d1_split  <= mem_wdata;
                        3'd4: d1_mouse  <= mem_wdata;
                        default: ;
                    endcase
                end
            end

            pano5250_display #(
                .FONT_HEX (FONT_HEX)
            ) u_disp1 (
                .pix_clk      (pix_clk),
                .rst          (pix_rst),
                .wr_clk       (clk),
                .wr_en        (d1_is_cell && bus_we),
                .wr_addr      (mem_addr[13:2]),
                .wr_data      (mem_wdata[15:0]),
                .mode_timing  (d1_ctrl[0]),
                .video_mode   (2'd0),
                .mode_132     (d1_ctrl[1]),
                .palette_sel  (d1_ctrl[3:2]),
                .scanline_en  (d1_ctrl[4]),
                .oia_rule_en  (d1_ctrl[5]),
                .split_en     (d1_ctrl[6]),
                .split_row    (d1_split[4:0]),
                .cursor_en    (d1_ctrl[7]),
                .cursor_block (d1_ctrl[8]),
                .cursor_blink (d1_ctrl[9]),
                .cursor_row   (d1_cursor[4:0]),
                .cursor_col   (d1_cursor[15:8]),
                .mouse_en     (d1_mouse[16]),
                .mouse_row    (d1_mouse[4:0]),
                .mouse_col    (d1_mouse[15:8]),
                .rgb_r        (d1_r),
                .rgb_g        (d1_g),
                .rgb_b        (d1_b),
                .hsync_out    (d1_hsync),
                .vsync_out    (d1_vsync),
                .de_out       (d1_de),
                .frame_tick   (d1_ft)
            );
            wire _unused_d1 = d1_ft;
        end else begin : gen_no_head1
            always @(*) begin
                d1_ctrl   = 32'd0;
                d1_cursor = 32'd0;
                d1_split  = 32'd0;
                d1_mouse  = 32'd0;
            end
            assign d1_r     = 8'd0;
            assign d1_g     = 8'd0;
            assign d1_b     = 8'd0;
            assign d1_hsync = 1'b0;
            assign d1_vsync = 1'b0;
            assign d1_de    = 1'b0;
        end
    endgenerate

    // Silence unused frame_tick
    wire _unused_ft = d0_ft;

    // ------------------------------------------------------------------
    // 5. Read data & ready mux
    // ------------------------------------------------------------------
    wire [31:0] lpddr_csr_rdata;
    wire [31:0] lpddr_bus_rdata;
    wire        lpddr_done_w;

    generate
        if (ENABLE_LPDDR == 1) begin : gen_lpddr_bridge
            localparam [1:0] L_IDLE = 2'd0;
            localparam [1:0] L_REQ  = 2'd1;
            localparam [1:0] L_WAIT = 2'd2;

            reg [1:0]  l_state;
            reg [2:0]  lpddr_tap_r;
            reg        l_req_r;
            reg        l_we_r;
            reg [24:2] l_addr_r;
            reg [31:0] l_wdata_r;
            reg [3:0]  l_wstrb_r;
            reg [31:0] l_rdata_r;
            reg        l_done_r;

            always @(posedge clk) begin
                if (rst) begin
                    l_state     <= L_IDLE;
                    lpddr_tap_r <= 3'd4;
                    l_req_r     <= 1'b0;
                    l_we_r      <= 1'b0;
                    l_addr_r    <= 23'd0;
                    l_wdata_r   <= 32'd0;
                    l_wstrb_r   <= 4'd0;
                    l_rdata_r   <= 32'd0;
                    l_done_r    <= 1'b0;
                end else begin
                    if (sel_lpddr_csr && mem_wstrb[0]) begin
                        lpddr_tap_r <= mem_wdata[2:0];
                    end

                    if (l_done_r) begin
                        l_done_r <= 1'b0;
                    end

                    case (l_state)
                        L_IDLE: begin
                            if (sel_lpddr && !l_done_r) begin
                                l_we_r    <= bus_we;
                                l_addr_r  <= mem_addr[24:2];
                                l_wdata_r <= mem_wdata;
                                l_wstrb_r <= mem_wstrb;
                                l_req_r   <= 1'b1;
                                l_state   <= L_REQ;
                            end
                        end
                        L_REQ: begin
                            if (lpddr_ready) begin
                                l_req_r <= 1'b0;
                                l_state <= L_WAIT;
                            end
                        end
                        L_WAIT: begin
                            if (!l_we_r) begin
                                if (lpddr_rvalid) begin
                                    l_rdata_r <= lpddr_rdata;
                                    l_done_r  <= 1'b1;
                                    l_state   <= L_IDLE;
                                end
                            end else if (lpddr_ready) begin
                                l_done_r <= 1'b1;
                                l_state  <= L_IDLE;
                            end
                        end
                        default: begin
                            l_req_r <= 1'b0;
                            l_state <= L_IDLE;
                        end
                    endcase
                end
            end

            assign lpddr_rd_tap    = lpddr_tap_r;
            assign lpddr_req       = l_req_r;
            assign lpddr_we        = l_we_r;
            assign lpddr_addr      = l_addr_r;
            assign lpddr_wdata     = l_wdata_r;
            assign lpddr_wstrb     = l_wstrb_r;
            assign lpddr_bus_rdata = l_rdata_r;
            assign lpddr_done_w    = l_done_r;
            assign lpddr_csr_rdata = {22'd0, lpddr_ready, lpddr_init_done, 5'd0, lpddr_tap_r};
        end else begin : gen_no_lpddr
            assign lpddr_rd_tap    = 3'd4;
            assign lpddr_req       = 1'b0;
            assign lpddr_we        = 1'b0;
            assign lpddr_addr      = 23'd0;
            assign lpddr_wdata     = 32'd0;
            assign lpddr_wstrb     = 4'd0;
            assign lpddr_bus_rdata = 32'd0;
            assign lpddr_done_w    = 1'b1;
            assign lpddr_csr_rdata = 32'd0;
            wire _unused_lpddr = lpddr_init_done | |lpddr_rdata | lpddr_rvalid | lpddr_ready;
        end
    endgenerate

    assign mem_ready = sel_sram ? sram_ready_r : (sel_isp ? isp_ready : (sel_lpddr ? lpddr_done_w : mem_valid));

    generate
        if (USE_ISP1760_USB == 1) begin : gen_usb_isp1760
            pano5250_isp1760_bridge #(
                .CLK_MHZ (25)
            ) u_isp1760 (
                .clk            (clk),
                .rst            (rst),
                .usb_dcm_locked (usb_dcm_locked),
                .sel            (sel_isp),
                .addr           (mem_addr[18:0]),
                .wdata          (mem_wdata),
                .wstrb          (mem_wstrb),
                .rdata          (isp_rdata),
                .ready          (isp_ready),
                .usb_cs_n       (usb_cs_n),
                .usb_rd_n       (usb_rd_n),
                .usb_wr_n       (usb_wr_n),
                .usb_irq        (usb_irq_i),
                .usb_a          (usb_a),
                .usb_d_o        (usb_d_o),
                .usb_d_i        (usb_d_i),
                .usb_d_oe       (usb_d_oe),
                .uhub_hs_ind    (uhub_hs_ind),
                .uhub_scl_oe_n  (uhub_scl_oe_n),
                .uhub_scl_i     (uhub_scl_i),
                .uhub_sda_oe_n  (uhub_sda_oe_n),
                .uhub_sda_i     (uhub_sda_i)
            );
        end else begin : gen_no_isp1760
            assign isp_rdata     = 32'd0;
            assign isp_ready     = 1'b1;
            assign usb_cs_n      = 1'b1;
            assign usb_rd_n      = 1'b1;
            assign usb_wr_n      = 1'b1;
            assign usb_a         = 17'd0;
            assign usb_d_o       = 16'd0;
            assign usb_d_oe      = 1'b0;
            assign uhub_scl_oe_n = 1'b1;
            assign uhub_sda_oe_n = 1'b1;
            wire _unused_isp = usb_dcm_locked | |usb_d_i | uhub_hs_ind | uhub_scl_i | uhub_sda_i;
        end
    endgenerate

    always @(*) begin
        if (sel_sram)
            mem_rdata = sram_rdata;
        else if (sel_uart)
            mem_rdata = uart_rdata;
        else if (sel_spi)
            mem_rdata = spi_rdata;
        else if (sel_timer)
            mem_rdata = timer_rdata;
        else if (sel_audio)
            mem_rdata = audio_rdata;
        else if (sel_eth)
            mem_rdata = eth_rdata;
        else if (sel_crypto)
            mem_rdata = crypto_rdata;
        else if (sel_usb)
            mem_rdata = usb_rdata;
        else if (sel_isp)
            mem_rdata = isp_rdata;
        else if (sel_lpddr_csr)
            mem_rdata = lpddr_csr_rdata;
        else if (sel_lpddr)
            mem_rdata = lpddr_bus_rdata;
        else if (sel_disp0) begin
            case (mem_addr[4:2])
                3'd0:    mem_rdata = d0_ctrl;
                3'd1:    mem_rdata = d0_cursor;
                3'd2:    mem_rdata = d0_split;
                3'd3:    mem_rdata = {31'd0, d0_ft};
                3'd4:    mem_rdata = d0_mouse;
                default: mem_rdata = 32'd0;
            endcase
        end else if (sel_disp1) begin
            case (mem_addr[4:2])
                3'd0:    mem_rdata = d1_ctrl;
                3'd1:    mem_rdata = d1_cursor;
                3'd2:    mem_rdata = d1_split;
                3'd4:    mem_rdata = d1_mouse;
                default: mem_rdata = 32'd0;
            endcase
        end else
            mem_rdata = 32'd0;
    end

endmodule
