// SPDX-License-Identifier: MIT
// Pano5250 — Clean-room IEEE 802.3 Clause-22 MDIO Master
//
// Clocked from 50 MHz sys_clk. Default CLK_DIV = 20 -> MDC = 1.25 MHz.
// Frame format: 32x '1' preamble + ST(01) + OP(10 read / 01 write) +
//               PHYAD[4:0] + REGAD[4:0] + TA(Z0 read / 10 write) + DATA[15:0].

module pano5250_mdio #(
    parameter [7:0] CLK_DIV = 8'd20
) (
    input  wire        clk,
    input  wire        rst,

    input  wire        start,
    input  wire        is_write,
    input  wire [4:0]  phy_addr,
    input  wire [4:0]  reg_addr,
    input  wire [15:0] wdata,

    output reg         busy,
    output reg  [15:0] rdata,

    output reg         mdc,
    output reg         mdio_o,
    output reg         mdio_oe,
    input  wire        mdio_i
);

    reg [7:0]  div_cnt;
    reg [6:0]  bit_idx;   // 0..63
    reg        op_write;
    reg [63:0] tx_frame;
    reg [15:0] rx_shift;

    // 64-bit frame builder:
    //   [63:32] preamble = 32'hFFFF_FFFF
    //   [31:30] ST       = 2'b01
    //   [29:28] OP       = write ? 2'b01 : 2'b10
    //   [27:23] PHYAD
    //   [22:18] REGAD
    //   [17:16] TA       = write ? 2'b10 : 2'b11 (ignored, hi-Z on read)
    //   [15:0]  DATA
    wire [63:0] next_frame = {
        32'hFFFF_FFFF,
        2'b01,
        is_write ? 2'b01 : 2'b10,
        phy_addr,
        reg_addr,
        is_write ? 2'b10 : 2'b11,
        wdata
    };

    wire [5:0] out_bit_pos = 6'd63 - bit_idx[5:0];

    always @(posedge clk) begin
        if (rst) begin
            busy     <= 1'b0;
            rdata    <= 16'd0;
            mdc      <= 1'b0;
            mdio_o   <= 1'b1;
            mdio_oe  <= 1'b0;
            div_cnt  <= 8'd0;
            bit_idx  <= 7'd0;
            op_write <= 1'b0;
            tx_frame <= 64'd0;
            rx_shift <= 16'd0;
        end else if (!busy) begin
            mdc     <= 1'b0;
            mdio_o  <= 1'b1;
            mdio_oe <= 1'b0;
            div_cnt <= 8'd0;
            if (start) begin
                busy     <= 1'b1;
                op_write <= is_write;
                tx_frame <= next_frame;
                bit_idx  <= 7'd0;
                rx_shift <= 16'd0;
                mdio_o   <= 1'b1;
                mdio_oe  <= 1'b1;
            end
        end else begin
            if (div_cnt + 8'd1 >= CLK_DIV) begin
                div_cnt <= 8'd0;
                if (!mdc) begin
                    // Rising edge of MDC: PHY samples mdio_o; master samples mdio_i on read
                    mdc <= 1'b1;
                    if (!op_write && (bit_idx >= 7'd48) && (bit_idx <= 7'd63)) begin
                        rx_shift <= {rx_shift[14:0], mdio_i};
                    end
                end else begin
                    // Falling edge of MDC: advance to next bit
                    mdc <= 1'b0;
                    if (bit_idx == 7'd63) begin
                        busy    <= 1'b0;
                        mdio_oe <= 1'b0;
                        mdio_o  <= 1'b1;
                        if (!op_write) begin
                            rdata <= rx_shift;
                        end
                    end else begin
                        bit_idx <= bit_idx + 7'd1;
                        // Drive next bit on falling edge (except hi-Z during read TA+DATA)
                        if (!op_write && (bit_idx + 7'd1 >= 7'd46)) begin
                            mdio_oe <= 1'b0;
                            mdio_o  <= 1'b1;
                        end else begin
                            mdio_oe <= 1'b1;
                            mdio_o  <= tx_frame[out_bit_pos - 6'd1];
                        end
                    end
                end
            end else begin
                div_cnt <= div_cnt + 8'd1;
            end
        end
    end

endmodule
