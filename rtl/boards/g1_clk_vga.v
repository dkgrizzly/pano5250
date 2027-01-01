// SPDX-License-Identifier: MIT
// Pano5250 — Clean-room clock, reset, and pad wrapper for Pano Logic G1
//
// Input:  osc_clk = 100.000 MHz (pin U10)
// Clocks:
//   - u_dcm_sys: 100 MHz -> clk_50 (50 MHz), clk_100 (100 MHz), clk_25 (25 MHz)
//   - u_dcm_usb:  50 MHz -> clk_24 (24.000 MHz -> idt_iclk)
//   - u_bufg_pix: BUFGMUX selecting clk_25 fallback (I0) or ICS307 idt_clk1 (I1)
//   - vga_clk:    inverted ODDR2 on pix_clk (mid-eye latch for TI THS8135 DAC)
//   - eth_refclk: 25.000 MHz ODDR2 on clk_25 (Micrel KSZ8721BL PHY refclk)
//
// Left-edge I/O signals (ICS307, UART, MDIO, MII TX) use explicit fabric FFs
// (IOB = "FALSE") to avoid packing into faulty left-edge IOB registers.

module g1_clk_vga (
    input  wire       osc_clk,
    input  wire       rst,
    output wire       sys_clk,
    output wire       clk_50_o,
    output wire       clk_100_o,
    output wire       pix_clk,
    output wire       dcm_locked,
    output wire       usb_dcm_locked,
    output wire       clk100_hb,

    // IDT ICS307M-02LF interface
    input  wire       pix_clk_sel,
    input  wire       idt_sclk_i,
    input  wire       idt_data_i,
    input  wire       idt_strobe_i,
    output wire       idt_sclk,
    output wire       idt_data,
    output wire       idt_strobe,
    output wire       idt_iclk,
    input  wire       idt_clk1,

    // Debug UART fabric-registered pads
    input  wire       uart_txd_i,
    output wire       uart_txd,
    input  wire       uart_rxd,
    output wire       uart_rxd_o,

    // TI THS8135 VGA DAC clock
    output wire       vga_clk,

    // Micrel KSZ8721BL 10/100 MII clocks, TX fabric FFs & MDIO pad
    output wire       eth_refclk,
    input  wire       eth_rxc,
    input  wire       eth_txc,
    output wire       eth_rx_clk,
    output wire       eth_tx_clk,
    input  wire       eth_txen_i,
    input  wire [3:0] eth_txd_i,
    output wire       eth_txen,
    output wire [3:0] eth_txd,
    input  wire        eth_mdio_o,
    input  wire        eth_mdio_oe,
    output wire        eth_mdio_i,
    inout  wire        eth_mdio,

    // USB2513 hub (24 MHz) & ISP1760BE host (12 MHz) clocks and bidirectional IOBUFs
    output wire        uhub_clkin,
    output wire        usb_clkin,
    input  wire [15:0] usb_d_o,
    input  wire        usb_d_oe,
    output wire [15:0] usb_d_i,
    inout  wire [15:0] usb_d,
    input  wire        uhub_scl_oe_n,
    output wire        uhub_scl_i,
    inout  wire        uhub_scl,
    input  wire        uhub_sda_oe_n,
    output wire        uhub_sda_i,
    inout  wire        uhub_sda
);

    wire clk_100_in;
    wire clk_100_raw, clk_50_raw, clk_25_raw, clk_24_raw;
    wire clk_100, clk_50, clk_25, clk_24;
    wire idt_clk1_ibuf;
    wire pix_clk_25_raw;
    wire pix_sel_q;
    wire eth_rxc_ibuf, eth_txc_ibuf;
    wire mdio_o_q, mdio_i_raw;

    IBUFG u_ibufg_osc (.I(osc_clk), .O(clk_100_in));

    /* verilator lint_off PINCONNECTEMPTY */
    DCM_SP #(
        .CLKIN_DIVIDE_BY_2     ("TRUE"),
        .CLKIN_PERIOD          (10.0),
        .CLK_FEEDBACK          ("1X"),
        .CLKDV_DIVIDE          (2.0),
        .CLKOUT_PHASE_SHIFT    ("NONE"),
        .DESKEW_ADJUST         ("SYSTEM_SYNCHRONOUS"),
        .DLL_FREQUENCY_MODE    ("LOW"),
        .DUTY_CYCLE_CORRECTION ("TRUE"),
        .PHASE_SHIFT           (0),
        .STARTUP_WAIT          ("FALSE")
    ) u_dcm_sys (
        .CLKIN    (clk_100_in),
        .CLKFB    (clk_50),
        .RST      (1'b0),
        .PSCLK    (1'b0),
        .PSEN     (1'b0),
        .PSINCDEC (1'b0),
        .DSSEN    (1'b0),
        .CLK0     (clk_50_raw),
        .CLK90    (),
        .CLK180   (),
        .CLK270   (),
        .CLK2X    (clk_100_raw),
        .CLK2X180 (),
        .CLKDV    (clk_25_raw),
        .CLKFX    (),
        .CLKFX180 (),
        .LOCKED   (dcm_locked),
        .STATUS   (),
        .PSDONE   ()
    );
    /* verilator lint_on PINCONNECTEMPTY */

    BUFG u_bufg_100 (.I(clk_100_raw), .O(clk_100));
    BUFG u_bufg_50  (.I(clk_50_raw),  .O(clk_50));
    BUFG u_bufg_25  (.I(clk_25_raw),  .O(clk_25));

    // Keep clk_100 active so u_bufg_100 is retained by MAP
    reg hb100_q = 1'b0;
    always @(posedge clk_100) begin
        hb100_q <= ~hb100_q;
    end
    assign clk100_hb = hb100_q;

    /* verilator lint_off PINCONNECTEMPTY */
    DCM_SP #(
        .CLKIN_DIVIDE_BY_2     ("FALSE"),
        .CLKIN_PERIOD          (20.0),
        .CLK_FEEDBACK          ("NONE"),
        .CLKOUT_PHASE_SHIFT    ("NONE"),
        .DESKEW_ADJUST         ("SYSTEM_SYNCHRONOUS"),
        .DFS_FREQUENCY_MODE    ("LOW"),
        .DLL_FREQUENCY_MODE    ("LOW"),
        .DUTY_CYCLE_CORRECTION ("TRUE"),
        .CLKFX_MULTIPLY        (12),
        .CLKFX_DIVIDE          (25),
        .STARTUP_WAIT          ("FALSE")
    ) u_dcm_usb (
        .CLKIN    (clk_50),
        .CLKFB    (1'b0),
        .RST      (!dcm_locked),
        .PSCLK    (1'b0),
        .PSEN     (1'b0),
        .PSINCDEC (1'b0),
        .DSSEN    (1'b0),
        .CLK0     (),
        .CLK90    (),
        .CLK180   (),
        .CLK270   (),
        .CLK2X    (),
        .CLK2X180 (),
        .CLKDV    (),
        .CLKFX    (clk_24_raw),
        .CLKFX180 (),
        .LOCKED   (usb_dcm_locked),
        .STATUS   (),
        .PSDONE   ()
    );
    /* verilator lint_on PINCONNECTEMPTY */

    BUFG u_bufg_24 (.I(clk_24_raw), .O(clk_24));

    assign sys_clk   = clk_25;
    assign clk_50_o  = clk_50;
    assign clk_100_o = clk_100;
    assign idt_iclk  = clk_24;

    (* KEEP = "TRUE" *)
    FDCE #(.INIT(1'b0)) u_pix_clk_25_ff (
        .C   (clk_50),
        .CE  (1'b1),
        .CLR (1'b0),
        .D   (~pix_clk_25_raw),
        .Q   (pix_clk_25_raw)
    );

    // Unused when async clear is tied low (inputs reset synchronously to 0)
    wire _unused_rst = rst;

    (* KEEP = "TRUE" *)
    FDCE #(.INIT(1'b0)) u_pix_sel_ff (
        .C   (clk_25),
        .CE  (1'b1),
        .CLR (1'b0),
        .D   (pix_clk_sel),
        .Q   (pix_sel_q)
    );

    IBUFG u_ibufg_idt_clk1 (
        .I (idt_clk1),
        .O (idt_clk1_ibuf)
    );

    BUFGMUX u_bufg_pix (
        .I0 (pix_clk_25_raw),
        .I1 (idt_clk1_ibuf),
        .S  (pix_sel_q),
        .O  (pix_clk)
    );

    // Inverted ODDR2 clock forwarding so THS8135 samples RGB888 mid-eye
    ODDR2 #(
        .DDR_ALIGNMENT ("NONE"),
        .INIT          (1'b0),
        .SRTYPE        ("SYNC")
    ) u_oddr_vga_clk (
        .Q  (vga_clk),
        .C0 (pix_clk),
        .C1 (~pix_clk),
        .CE (1'b1),
        .D0 (1'b0),
        .D1 (1'b1),
        .R  (1'b0),
        .S  (1'b0)
    );

    // 25.000 MHz reference clock forwarding for Micrel KSZ8721BL PHY (pin J1)
    ODDR2 #(
        .DDR_ALIGNMENT ("NONE"),
        .INIT          (1'b0),
        .SRTYPE        ("SYNC")
    ) u_oddr_eth_ref (
        .Q  (eth_refclk),
        .C0 (clk_25),
        .C1 (~clk_25),
        .CE (1'b1),
        .D0 (1'b1),
        .D1 (1'b0),
        .R  (1'b0),
        .S  (1'b0)
    );

    // Fabric-only output/input registers for left-edge ICS307, UART, MII TX, and MDIO
    (* IOB = "FALSE", KEEP = "TRUE" *)
    FDCE #(.INIT(1'b0)) u_idt_sclk_ff (
        .C(clk_25), .CE(1'b1), .CLR(1'b0), .D(idt_sclk_i), .Q(idt_sclk)
    );
    (* IOB = "FALSE", KEEP = "TRUE" *)
    FDCE #(.INIT(1'b0)) u_idt_data_ff (
        .C(clk_25), .CE(1'b1), .CLR(1'b0), .D(idt_data_i), .Q(idt_data)
    );
    (* IOB = "FALSE", KEEP = "TRUE" *)
    FDCE #(.INIT(1'b0)) u_idt_strobe_ff (
        .C(clk_25), .CE(1'b1), .CLR(1'b0), .D(idt_strobe_i), .Q(idt_strobe)
    );

    (* IOB = "FALSE", KEEP = "TRUE" *)
    FDPE #(.INIT(1'b1)) u_tx_out_ff (
        .C(clk_25), .CE(1'b1), .PRE(1'b0), .D(uart_txd_i), .Q(uart_txd)
    );
    (* IOB = "FALSE", KEEP = "TRUE" *)
    FDPE #(.INIT(1'b1)) u_rxd_in_ff (
        .C(clk_25), .CE(1'b1), .PRE(1'b0), .D(uart_rxd), .Q(uart_rxd_o)
    );

    IBUFG u_ibufg_rxc (.I(eth_rxc), .O(eth_rxc_ibuf));
    BUFG  u_bufg_rxc  (.I(eth_rxc_ibuf), .O(eth_rx_clk));

    IBUFG u_ibufg_txc (.I(eth_txc), .O(eth_txc_ibuf));
    BUFG  u_bufg_txc  (.I(eth_txc_ibuf), .O(eth_tx_clk));

    // Keep MII TX outputs in fabric FFs so map -pr b avoids faulty left-edge IOB OFF1/OFF2
    (* IOB = "FALSE", KEEP = "TRUE" *)
    FDCE #(.INIT(1'b0)) u_eth_txen_ff (
        .C(eth_tx_clk), .CE(1'b1), .CLR(1'b0), .D(eth_txen_i), .Q(eth_txen)
    );
    (* IOB = "FALSE", KEEP = "TRUE" *)
    FDCE #(.INIT(1'b0)) u_eth_txd0_ff (
        .C(eth_tx_clk), .CE(1'b1), .CLR(1'b0), .D(eth_txd_i[0]), .Q(eth_txd[0])
    );
    (* IOB = "FALSE", KEEP = "TRUE" *)
    FDCE #(.INIT(1'b0)) u_eth_txd1_ff (
        .C(eth_tx_clk), .CE(1'b1), .CLR(1'b0), .D(eth_txd_i[1]), .Q(eth_txd[1])
    );
    (* IOB = "FALSE", KEEP = "TRUE" *)
    FDCE #(.INIT(1'b0)) u_eth_txd2_ff (
        .C(eth_tx_clk), .CE(1'b1), .CLR(1'b0), .D(eth_txd_i[2]), .Q(eth_txd[2])
    );
    (* IOB = "FALSE", KEEP = "TRUE" *)
    FDCE #(.INIT(1'b0)) u_eth_txd3_ff (
        .C(eth_tx_clk), .CE(1'b1), .CLR(1'b0), .D(eth_txd_i[3]), .Q(eth_txd[3])
    );

    (* IOB = "FALSE", KEEP = "TRUE" *)
    FDCE #(.INIT(1'b0)) u_mdio_o_ff (
        .C(clk_25), .CE(1'b1), .CLR(1'b0), .D(eth_mdio_o), .Q(mdio_o_q)
    );
    (* IOB = "FALSE", KEEP = "TRUE" *)
    FDPE #(.INIT(1'b1)) u_mdio_i_ff (
        .C(clk_25), .CE(1'b1), .PRE(1'b0), .D(mdio_i_raw), .Q(eth_mdio_i)
    );

    IOBUF u_iobuf_mdio (
        .I  (mdio_o_q),
        .O  (mdio_i_raw),
        .T  (!eth_mdio_oe),
        .IO (eth_mdio)
    );

    // 24.000 MHz clock forwarding for SMSC USB2513 hub (pin L2)
    ODDR2 #(
        .DDR_ALIGNMENT ("NONE"),
        .INIT          (1'b0),
        .SRTYPE        ("SYNC")
    ) u_oddr_uhub_clkin (
        .Q  (uhub_clkin),
        .C0 (clk_24),
        .C1 (~clk_24),
        .CE (1'b1),
        .D0 (1'b1),
        .D1 (1'b0),
        .R  (1'b0),
        .S  (1'b0)
    );

    // 12.000 MHz clock divider for NXP ISP1760BE (pin K6, fabric FF)
    wire usb_clk12_q;
    (* IOB = "FALSE", KEEP = "TRUE" *)
    FDCE #(.INIT(1'b0)) u_usb_clk12_ff (
        .C   (clk_24),
        .CE  (1'b1),
        .CLR (1'b0),
        .D   (~usb_clk12_q),
        .Q   (usb_clk12_q)
    );
    assign usb_clkin = usb_clk12_q;

    genvar bi;
    generate
        for (bi = 0; bi < 16; bi = bi + 1) begin : gen_usb_d_iob
            IOBUF u_iobuf_usb_d (
                .I  (usb_d_o[bi]),
                .O  (usb_d_i[bi]),
                .T  (!usb_d_oe),
                .IO (usb_d[bi])
            );
        end
    endgenerate

    IOBUF u_iobuf_uhub_scl (
        .I  (1'b0),
        .O  (uhub_scl_i),
        .T  (uhub_scl_oe_n),
        .IO (uhub_scl)
    );

    IOBUF u_iobuf_uhub_sda (
        .I  (1'b0),
        .O  (uhub_sda_i),
        .T  (uhub_sda_oe_n),
        .IO (uhub_sda)
    );

endmodule
