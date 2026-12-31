// SPDX-License-Identifier: MIT
// Pano5250 — Clean-room Spartan-6 PLL + CH7301C ODDR2 DVI0 output wrapper
//
// Input:  osc_clk = 125.000 MHz from Marvell 88E1119R PHY (pin Y13)
// VCO:    125 / 5 * 26 = 650.000 MHz
// Outputs:
//   pix_clk   = 650 / 6  = 108.333 MHz (1280x1024@60Hz VESA nominal 108.000 MHz)
//   pix_clk_n = 108.333 MHz, 180 deg phase
//   sys_clk   = 650 / 13 =  50.000 MHz (SoC & I2C)
//   uhub_clk  = 24.000 MHz from u_pll_usb (SMSC USB2514 hub)

module g2_clk_dvi (
    input  wire        osc_clk,
    output wire        sys_clk,
    output wire        pix_clk,
    output wire        uhub_clkin,
    output wire        dvi1_clk_p,
    output wire        pll_locked,

    // RGB888 input (pix_clk domain) for Head 0
    input  wire [7:0]  rgb_r,
    input  wire [7:0]  rgb_g,
    input  wire [7:0]  rgb_b,

    // RGB888 input (pix_clk domain) for Head 1
    input  wire [7:0]  rgb1_r,
    input  wire [7:0]  rgb1_g,
    input  wire [7:0]  rgb1_b,

    // CH7301C DVI0 12-bit DDR outputs
    output wire [11:0] dvi0_data,
    output wire        dvi0_clk_p,
    output wire        dvi0_clk_n,

    // CH7301C DVI1 12-bit DDR outputs
    output wire [11:0] dvi1_data,

    // Ethernet GMII/MII clock forwarding & MDIO IOBUF
    input  wire        eth_mii_mode,
    input  wire        eth_rxc,
    input  wire        eth_txc,
    input  wire        eth_txen_i,
    input  wire [7:0]  eth_txd_i,
    output wire        eth_tx_clk,
    output wire        eth_rx_clk,
    output wire        eth_gtx_clk,
    output wire        eth_txen,
    output wire [7:0]  eth_txd,
    input  wire        eth_mdio_o,
    input  wire        eth_mdio_oe,
    output wire        eth_mdio_i,
    inout  wire        eth_mdio,

    // USB3300 ULPI 60 MHz clock, exact 24.000 MHz USB2514 hub clock & data IOBUFs
    input  wire        ulpi_clk,
    input  wire        usb_pll_rst,
    output wire        ulpi_clk_buf,
    output wire        ulpi_pll_locked,
    input  wire [7:0]  ulpi_data_o,
    input  wire        ulpi_data_t,
    output wire [7:0]  ulpi_data_i,
    inout  wire [7:0]  ulpi_data,

    // CH7301C open-drain I2C pads
    input  wire        enc_scl_oe,
    input  wire        enc_sda_oe,
    output wire        enc_scl_i,
    output wire        enc_sda_i,
    inout  wire        enc_scl,
    inout  wire        enc_sda
);

    wire osc_ibuf;
    wire eth_rxc_ibuf, eth_txc_ibuf;
    wire ulpi_ibuf, usb_clkfb_unused, ulpi_fb_raw, ulpi_fb_buf, ulpi_60_raw, uhub_24_raw, uhub_24_n_raw;
    wire clkfb_out;
    wire pix_raw, pix_n_raw, pix_90_raw, sys_raw, uhub_unused0, uhub_unused1;
    wire pix_clk_n, pix_clk_90, uhub_clk, uhub_clk_n;

    IBUFG u_ibufg_osc (.I(osc_clk), .O(osc_ibuf));

    PLL_BASE #(
        .BANDWIDTH          ("OPTIMIZED"),
        .CLK_FEEDBACK       ("CLKFBOUT"),
        .COMPENSATION       ("INTERNAL"),
        .DIVCLK_DIVIDE      (5),
        .CLKFBOUT_MULT      (26),
        .CLKFBOUT_PHASE     (0.0),
        .CLKOUT0_DIVIDE     (6),
        .CLKOUT0_PHASE      (0.0),
        .CLKOUT0_DUTY_CYCLE (0.5),
        .CLKOUT1_DIVIDE     (6),
        .CLKOUT1_PHASE      (180.0),
        .CLKOUT1_DUTY_CYCLE (0.5),
        .CLKOUT2_DIVIDE     (13),
        .CLKOUT2_PHASE      (0.0),
        .CLKOUT2_DUTY_CYCLE (0.5),
        .CLKOUT3_DIVIDE     (27),
        .CLKOUT3_PHASE      (0.0),
        .CLKOUT3_DUTY_CYCLE (0.5),
        .CLKOUT4_DIVIDE     (27),
        .CLKOUT4_PHASE      (180.0),
        .CLKOUT4_DUTY_CYCLE (0.5),
        .CLKOUT5_DIVIDE     (6),
        .CLKOUT5_PHASE      (270.0),
        .CLKOUT5_DUTY_CYCLE (0.5),
        .CLKIN_PERIOD       (8.000),
        .REF_JITTER         (0.010)
    ) u_pll (
        .CLKIN    (osc_ibuf),
        .CLKFBIN  (clkfb_out),
        .RST      (1'b0),
        .CLKFBOUT (clkfb_out),
        .CLKOUT0  (pix_raw),
        .CLKOUT1  (pix_n_raw),
        .CLKOUT2  (sys_raw),
        .CLKOUT3  (uhub_unused0),
        .CLKOUT4  (uhub_unused1),
        .CLKOUT5  (pix_90_raw),
        .LOCKED   (pll_locked)
    );

    wire _unused_u_pll = uhub_unused0 | uhub_unused1;

    BUFG u_bufg_pix   (.I(pix_raw),    .O(pix_clk));
    BUFG u_bufg_pixn  (.I(pix_n_raw),  .O(pix_clk_n));
    BUFG u_bufg_pix90 (.I(pix_90_raw), .O(pix_clk_90));
    BUFG u_bufg_sys   (.I(sys_raw),    .O(sys_clk));

    // Exact 24.000000 MHz USB2514 hub clock derived from crystal-locked 50.000 MHz sys_clk
    // (breaks the uhub_clkin -> USB3300 -> ulpi_clk -> u_pll_usb -> uhub_clkin loop)
    wire clkfb24_out, pll24_locked;
    wire uhub_24_u2, uhub_24_u3, uhub_24_u4, uhub_24_u5;

    PLL_BASE #(
        .BANDWIDTH          ("OPTIMIZED"),
        .CLK_FEEDBACK       ("CLKFBOUT"),
        .COMPENSATION       ("INTERNAL"),
        .DIVCLK_DIVIDE      (2),
        .CLKFBOUT_MULT      (24),
        .CLKFBOUT_PHASE     (0.0),
        .CLKOUT0_DIVIDE     (25),
        .CLKOUT0_PHASE      (0.0),
        .CLKOUT0_DUTY_CYCLE (0.5),
        .CLKOUT1_DIVIDE     (25),
        .CLKOUT1_PHASE      (180.0),
        .CLKOUT1_DUTY_CYCLE (0.5),
        .CLKOUT2_DIVIDE     (25),
        .CLKOUT2_PHASE      (0.0),
        .CLKOUT2_DUTY_CYCLE (0.5),
        .CLKOUT3_DIVIDE     (25),
        .CLKOUT3_PHASE      (0.0),
        .CLKOUT3_DUTY_CYCLE (0.5),
        .CLKOUT4_DIVIDE     (25),
        .CLKOUT4_PHASE      (0.0),
        .CLKOUT4_DUTY_CYCLE (0.5),
        .CLKOUT5_DIVIDE     (25),
        .CLKOUT5_PHASE      (0.0),
        .CLKOUT5_DUTY_CYCLE (0.5),
        .CLKIN_PERIOD       (20.000),
        .REF_JITTER         (0.010)
    ) u_pll_24 (
        .CLKIN    (sys_clk),
        .CLKFBIN  (clkfb24_out),
        .RST      (!pll_locked),
        .CLKFBOUT (clkfb24_out),
        .CLKOUT0  (uhub_24_raw),
        .CLKOUT1  (uhub_24_n_raw),
        .CLKOUT2  (uhub_24_u2),
        .CLKOUT3  (uhub_24_u3),
        .CLKOUT4  (uhub_24_u4),
        .CLKOUT5  (uhub_24_u5),
        .LOCKED   (pll24_locked)
    );

    wire _unused_u_pll_24 = uhub_24_u2 | uhub_24_u3 | uhub_24_u4 | uhub_24_u5;

    // Deskewed SOURCE_SYNCHRONOUS 60 MHz ULPI clock (u_pll_usb only deskews ulpi_clk)
    IBUFG u_ibufg_ulpi (.I(ulpi_clk), .O(ulpi_ibuf));

    wire usb_u1, usb_u2, usb_u4, usb_u5;

    PLL_BASE #(
        .BANDWIDTH          ("OPTIMIZED"),
        .CLK_FEEDBACK       ("CLKOUT0"),
        .COMPENSATION       ("SOURCE_SYNCHRONOUS"),
        .DIVCLK_DIVIDE      (1),
        .CLKFBOUT_MULT      (1),
        .CLKFBOUT_PHASE     (0.0),
        .CLKOUT0_DIVIDE     (10),
        .CLKOUT0_PHASE      (0.0),
        .CLKOUT0_DUTY_CYCLE (0.5),
        .CLKOUT1_DIVIDE     (25),
        .CLKOUT1_PHASE      (0.0),
        .CLKOUT1_DUTY_CYCLE (0.5),
        .CLKOUT2_DIVIDE     (25),
        .CLKOUT2_PHASE      (180.0),
        .CLKOUT2_DUTY_CYCLE (0.5),
        .CLKOUT3_DIVIDE     (10),
        .CLKOUT3_PHASE      (-22.5),
        .CLKOUT3_DUTY_CYCLE (0.5),
        .CLKOUT4_DIVIDE     (25),
        .CLKOUT4_PHASE      (0.0),
        .CLKOUT4_DUTY_CYCLE (0.5),
        .CLKOUT5_DIVIDE     (25),
        .CLKOUT5_PHASE      (0.0),
        .CLKOUT5_DUTY_CYCLE (0.5),
        .CLKIN_PERIOD       (16.666),
        .REF_JITTER         (0.010)
    ) u_pll_usb (
        .CLKIN    (ulpi_ibuf),
        .CLKFBIN  (ulpi_fb_buf),
        .RST      (usb_pll_rst || !pll24_locked),
        .CLKFBOUT (usb_clkfb_unused),
        .CLKOUT0  (ulpi_fb_raw),
        .CLKOUT1  (usb_u1),
        .CLKOUT2  (usb_u2),
        .CLKOUT3  (ulpi_60_raw),
        .CLKOUT4  (usb_u4),
        .CLKOUT5  (usb_u5),
        .LOCKED   (ulpi_pll_locked)
    );

    wire _unused_u_pll_usb = usb_clkfb_unused | usb_u1 | usb_u2 | usb_u4 | usb_u5;

    BUFG u_bufg_ulpi_fb (.I(ulpi_fb_raw),   .O(ulpi_fb_buf));
    BUFG u_bufg_ulpi    (.I(ulpi_60_raw),   .O(ulpi_clk_buf));
    BUFG u_bufg_uhub    (.I(uhub_24_raw),   .O(uhub_clk));
    BUFG u_bufg_uhubn   (.I(uhub_24_n_raw), .O(uhub_clk_n));

    IBUFG u_ibufg_rxc (.I(eth_rxc), .O(eth_rxc_ibuf));
    BUFG  u_bufg_rxc  (.I(eth_rxc_ibuf), .O(eth_rx_clk));
    IBUFG u_ibufg_txc (.I(eth_txc), .O(eth_txc_ibuf));
    BUFGMUX #(
        .CLK_SEL_TYPE ("ASYNC")
    ) u_bufgmux_tx (
        .I0 (osc_ibuf),
        .I1 (eth_txc_ibuf),
        .S  (eth_mii_mode),
        .O  (eth_tx_clk)
    );

    ODDR2 #(
        .DDR_ALIGNMENT ("C0"),
        .INIT          (1'b0),
        .SRTYPE        ("ASYNC")
    ) u_oddr_eth_gtx (
        .Q  (eth_gtx_clk),
        .C0 (eth_tx_clk),
        .C1 (~eth_tx_clk),
        .CE (1'b1),
        .D0 (1'b0),
        .D1 (1'b1),
        .R  (1'b0),
        .S  (1'b0)
    );

    ODDR2 #(
        .DDR_ALIGNMENT ("C0"),
        .INIT          (1'b0),
        .SRTYPE        ("ASYNC")
    ) u_oddr_eth_txen (
        .Q  (eth_txen),
        .C0 (eth_tx_clk),
        .C1 (~eth_tx_clk),
        .CE (1'b1),
        .D0 (eth_txen_i),
        .D1 (eth_txen_i),
        .R  (1'b0),
        .S  (1'b0)
    );

    genvar tx_i;
    generate
        for (tx_i = 0; tx_i < 8; tx_i = tx_i + 1) begin : gen_eth_txd_oddr
            ODDR2 #(
                .DDR_ALIGNMENT ("C0"),
                .INIT          (1'b0),
                .SRTYPE        ("ASYNC")
            ) u_oddr_eth_txd (
                .Q  (eth_txd[tx_i]),
                .C0 (eth_tx_clk),
                .C1 (~eth_tx_clk),
                .CE (1'b1),
                .D0 (eth_txd_i[tx_i]),
                .D1 (eth_txd_i[tx_i]),
                .R  (1'b0),
                .S  (1'b0)
            );
        end
    endgenerate

    IOBUF u_iobuf_mdio (
        .I  (eth_mdio_o),
        .O  (eth_mdio_i),
        .T  (~eth_mdio_oe),
        .IO (eth_mdio)
    );

    // CH7301C IDF=0 12-bit DDR packing (verified on G2 Rev B capture):
    //   rising edge (D0)  = {R[7:0], G[7:4]}
    //   falling edge (D1) = {G[3:0], B[7:0]}
    wire [11:0] d_rise  = {rgb_r[7:0],  rgb_g[7:4]};
    wire [11:0] d_fall  = {rgb_g[3:0],  rgb_b[7:0]};
    wire [11:0] d1_rise = {rgb1_r[7:0], rgb1_g[7:4]};
    wire [11:0] d1_fall = {rgb1_g[3:0], rgb1_b[7:0]};

    genvar i;
    generate
        for (i = 0; i < 12; i = i + 1) begin : gen_dvi0_oddr
            ODDR2 #(
                .DDR_ALIGNMENT ("C0"),
                .INIT          (1'b0),
                .SRTYPE        ("ASYNC")
            ) u_oddr_d (
                .Q  (dvi0_data[i]),
                .C0 (pix_clk),
                .C1 (pix_clk_n),
                .CE (1'b1),
                .D0 (d_rise[i]),
                .D1 (d_fall[i]),
                .R  (1'b0),
                .S  (1'b0)
            );
            ODDR2 #(
                .DDR_ALIGNMENT ("C0"),
                .INIT          (1'b0),
                .SRTYPE        ("ASYNC")
            ) u_oddr_d1 (
                .Q  (dvi1_data[i]),
                .C0 (pix_clk),
                .C1 (pix_clk_n),
                .CE (1'b1),
                .D0 (d1_rise[i]),
                .D1 (d1_fall[i]),
                .R  (1'b0),
                .S  (1'b0)
            );
        end
    endgenerate

    ODDR2 #(
        .DDR_ALIGNMENT ("C0"),
        .INIT          (1'b0),
        .SRTYPE        ("ASYNC")
    ) u_oddr_clk_p (
        .Q  (dvi0_clk_p),
        .C0 (pix_clk_90),
        .C1 (~pix_clk_90),
        .CE (1'b1),
        .D0 (1'b1),
        .D1 (1'b0),
        .R  (1'b0),
        .S  (1'b0)
    );

    ODDR2 #(
        .DDR_ALIGNMENT ("C0"),
        .INIT          (1'b0),
        .SRTYPE        ("ASYNC")
    ) u_oddr_clk_n (
        .Q  (dvi0_clk_n),
        .C0 (pix_clk_90),
        .C1 (~pix_clk_90),
        .CE (1'b1),
        .D0 (1'b0),
        .D1 (1'b1),
        .R  (1'b0),
        .S  (1'b0)
    );

    ODDR2 #(
        .DDR_ALIGNMENT ("C0"),
        .INIT          (1'b0),
        .SRTYPE        ("ASYNC")
    ) u_oddr_dvi1_clk (
        .Q  (dvi1_clk_p),
        .C0 (pix_clk_90),
        .C1 (~pix_clk_90),
        .CE (1'b1),
        .D0 (1'b1),
        .D1 (1'b0),
        .R  (1'b0),
        .S  (1'b0)
    );

    ODDR2 #(
        .DDR_ALIGNMENT ("C0"),
        .INIT          (1'b0),
        .SRTYPE        ("ASYNC")
    ) u_oddr_uhub_clk (
        .Q  (uhub_clkin),
        .C0 (uhub_clk),
        .C1 (uhub_clk_n),
        .CE (1'b1),
        .D0 (1'b1),
        .D1 (1'b0),
        .R  (1'b0),
        .S  (1'b0)
    );

    // Open-drain I2C pads for CH7301C encoders
    IOBUF u_iobuf_scl (
        .I  (1'b0),
        .O  (enc_scl_i),
        .T  (~enc_scl_oe),
        .IO (enc_scl)
    );

    IOBUF u_iobuf_sda (
        .I  (1'b0),
        .O  (enc_sda_i),
        .T  (~enc_sda_oe),
        .IO (enc_sda)
    );

    // Bidirectional 8-bit ULPI data bus
    generate
        for (i = 0; i < 8; i = i + 1) begin : gen_ulpi_iobuf
            IOBUF u_iobuf_ulpi (
                .I  (ulpi_data_o[i]),
                .O  (ulpi_data_i[i]),
                .T  (ulpi_data_t),
                .IO (ulpi_data[i])
            );
        end
    endgenerate

endmodule
