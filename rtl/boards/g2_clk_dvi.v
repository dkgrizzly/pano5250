// SPDX-License-Identifier: MIT
// Pano5250 — Clean-room Spartan-6 PLL + CH7301C ODDR2 DVI0 output wrapper
//
// Input:  osc_clk = 125.000 MHz from Marvell 88E1119R PHY (pin Y13)
// VCO:    125 / 5 * 26 = 650.000 MHz
// Outputs:
//   pix_clk   = 650 / 6  = 108.333 MHz (1280x1024@60Hz VESA nominal 108.000 MHz)
//   pix_clk_n = 108.333 MHz, 180 deg phase
//   sys_clk   = 650 / 13 =  50.000 MHz (SoC & I2C)
//   uhub_clk  = 650 / 27 =  24.074 MHz (SMSC USB2514 hub)

module g2_clk_dvi (
    input  wire        osc_clk,
    output wire        sys_clk,
    output wire        pix_clk,
    output wire        uhub_clkin,
    output wire        dvi1_clk_p,
    output wire        pll_locked,

    // RGB888 input (pix_clk domain)
    input  wire [7:0]  rgb_r,
    input  wire [7:0]  rgb_g,
    input  wire [7:0]  rgb_b,

    // CH7301C DVI0 12-bit DDR outputs
    output wire [11:0] dvi0_data,
    output wire        dvi0_clk_p,
    output wire        dvi0_clk_n,

    // CH7301C open-drain I2C pads
    input  wire        enc_scl_oe,
    input  wire        enc_sda_oe,
    output wire        enc_scl_i,
    output wire        enc_sda_i,
    inout  wire        enc_scl,
    inout  wire        enc_sda
);

    wire osc_ibuf;
    wire clkfb_out;
    wire pix_raw, pix_n_raw, sys_raw, uhub_raw, uhub_n_raw;
    wire pix_clk_n, uhub_clk, uhub_clk_n;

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
        .CLKOUT3  (uhub_raw),
        .CLKOUT4  (uhub_n_raw),
        .LOCKED   (pll_locked)
    );

    BUFG u_bufg_pix   (.I(pix_raw),    .O(pix_clk));
    BUFG u_bufg_pixn  (.I(pix_n_raw),  .O(pix_clk_n));
    BUFG u_bufg_sys   (.I(sys_raw),    .O(sys_clk));
    BUFG u_bufg_uhub  (.I(uhub_raw),   .O(uhub_clk));
    BUFG u_bufg_uhubn (.I(uhub_n_raw), .O(uhub_clk_n));

    // CH7301C IDF=0 12-bit DDR packing (verified on G2 Rev B capture):
    //   rising edge (D0)  = {R[7:0], G[7:4]}
    //   falling edge (D1) = {G[3:0], B[7:0]}
    wire [11:0] d_rise = {rgb_r[7:0], rgb_g[7:4]};
    wire [11:0] d_fall = {rgb_g[3:0], rgb_b[7:0]};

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
        end
    endgenerate

    ODDR2 #(
        .DDR_ALIGNMENT ("C0"),
        .INIT          (1'b0),
        .SRTYPE        ("ASYNC")
    ) u_oddr_clk_p (
        .Q  (dvi0_clk_p),
        .C0 (pix_clk),
        .C1 (pix_clk_n),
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
        .C0 (pix_clk),
        .C1 (pix_clk_n),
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
        .C0 (pix_clk),
        .C1 (pix_clk_n),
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

endmodule
