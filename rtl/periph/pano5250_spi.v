// SPDX-License-Identifier: MIT
// Pano5250 — Clean-room Mode-0 SPI master peripheral
//
// Register map:
//   +0x00 CTRL   [0]=cs_n (default 1, active low)
//   +0x04 DATA   [7:0] Write starts 8-bit full-duplex transfer; read returns RX byte
//   +0x08 STATUS [0]=busy
//   +0x0C DIV    [7:0] Half-period divider in clk cycles

module pano5250_spi (
    input  wire        clk,
    input  wire        rst,

    input  wire        sel,
    input  wire [3:0]  addr,
    input  wire        we,
    input  wire [31:0] wdata,
    output reg  [31:0] rdata,

    output reg         spi_cs_n,
    output reg         spi_clk,
    output reg         spi_mosi,
    input  wire        spi_miso
);

    reg [7:0] div_reg;
    wire _unused_ok = |addr[1:0] | |wdata[31:8];
    reg [7:0] div_cnt;
    reg [7:0] shift_reg;
    reg [7:0] rx_reg;
    reg [3:0] bit_cnt;
    reg       busy;

    always @(posedge clk) begin
        if (rst) begin
            spi_cs_n  <= 1'b1;
            spi_clk   <= 1'b0;
            spi_mosi  <= 1'b0;
            div_reg   <= 8'd2;
            div_cnt   <= 8'd0;
            shift_reg <= 8'd0;
            rx_reg    <= 8'd0;
            bit_cnt   <= 4'd0;
            busy      <= 1'b0;
        end else begin
            if (sel && we) begin
                case (addr[3:2])
                    2'd0: spi_cs_n <= wdata[0];
                    2'd1: begin
                        if (!busy) begin
                            shift_reg <= wdata[7:0];
                            spi_mosi  <= wdata[7];
                            spi_clk   <= 1'b0;
                            div_cnt   <= div_reg;
                            bit_cnt   <= 4'd0;
                            busy      <= 1'b1;
                        end
                    end
                    2'd3: div_reg <= wdata[7:0];
                    default: ;
                endcase
            end

            if (busy) begin
                if (div_cnt == 8'd0) begin
                    div_cnt <= div_reg;
                    if (!spi_clk) begin
                        // Rising edge: sample MISO
                        spi_clk   <= 1'b1;
                        shift_reg <= {shift_reg[6:0], spi_miso};
                    end else begin
                        // Falling edge: shift out next MOSI bit
                        spi_clk <= 1'b0;
                        if (bit_cnt == 4'd7) begin
                            busy   <= 1'b0;
                            rx_reg <= shift_reg;
                        end else begin
                            bit_cnt  <= bit_cnt + 4'd1;
                            spi_mosi <= shift_reg[7];
                        end
                    end
                end else begin
                    div_cnt <= div_cnt - 8'd1;
                end
            end
        end
    end

    always @(*) begin
        case (addr[3:2])
            2'd0:    rdata = {31'd0, spi_cs_n};
            2'd1:    rdata = {24'd0, rx_reg};
            2'd2:    rdata = {31'd0, busy};
            2'd3:    rdata = {24'd0, div_reg};
            default: rdata = 32'd0;
        endcase
    end

endmodule
