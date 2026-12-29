// SPDX-License-Identifier: MIT
// Pano5250 — Clean-room 8N1 UART peripheral
//
// Register map (word offsets):
//   +0x00 TXDATA  [7:0]  Write starts transmission
//   +0x04 RXDATA  [7:0]  Read returns received byte and clears rx_valid
//   +0x08 STATUS  [0]=tx_busy, [1]=rx_valid
//   +0x0C DIV     [15:0] Clocks per bit (default 434 for 50 MHz / 115200)

module pano5250_uart #(
    parameter [15:0] DEFAULT_DIV = 16'd434
) (
    input  wire        clk,
    input  wire        rst,

    // MMIO bus
    input  wire        sel,
    input  wire [3:0]  addr,
    input  wire        we,
    input  wire [31:0] wdata,
    output reg  [31:0] rdata,

    // Serial pins
    output reg         txd,
    input  wire        rxd
);

    reg [15:0] baud_div;
    wire _unused_ok = |addr[1:0] | |wdata[31:16];

    // TX state
    reg [9:0]  tx_shift;
    reg [3:0]  tx_bit;
    reg [15:0] tx_cnt;
    reg        tx_busy;

    // RX state (2-FF synchronizer)
    reg [1:0]  rx_sync;
    reg [7:0]  rx_shift;
    reg [3:0]  rx_bit;
    reg [15:0] rx_cnt;
    reg        rx_busy;
    reg [7:0]  rx_data;
    reg        rx_valid;

    always @(posedge clk) begin
        if (rst) begin
            baud_div <= DEFAULT_DIV;
            txd      <= 1'b1;
            tx_shift <= 10'h3FF;
            tx_bit   <= 4'd0;
            tx_cnt   <= 16'd0;
            tx_busy  <= 1'b0;
            rx_sync  <= 2'b11;
            rx_shift <= 8'd0;
            rx_bit   <= 4'd0;
            rx_cnt   <= 16'd0;
            rx_busy  <= 1'b0;
            rx_data  <= 8'd0;
            rx_valid <= 1'b0;
        end else begin
            rx_sync <= {rx_sync[0], rxd};

            // MMIO writes
            if (sel && we) begin
                case (addr[3:2])
                    2'd0: begin
                        if (!tx_busy) begin
                            tx_shift <= {1'b1, wdata[7:0], 1'b0};
                            tx_bit   <= 4'd0;
                            tx_cnt   <= 16'd0;
                            tx_busy  <= 1'b1;
                        end
                    end
                    2'd3: baud_div <= wdata[15:0];
                    default: ;
                endcase
            end

            // Clear rx_valid on read of RXDATA
            if (sel && !we && (addr[3:2] == 2'd1)) begin
                rx_valid <= 1'b0;
            end

            // TX engine
            if (tx_busy) begin
                txd <= tx_shift[0];
                if (tx_cnt == baud_div - 16'd1) begin
                    tx_cnt   <= 16'd0;
                    tx_shift <= {1'b1, tx_shift[9:1]};
                    if (tx_bit == 4'd9) begin
                        tx_busy <= 1'b0;
                        txd     <= 1'b1;
                    end else begin
                        tx_bit <= tx_bit + 4'd1;
                    end
                end else begin
                    tx_cnt <= tx_cnt + 16'd1;
                end
            end

            // RX engine
            if (!rx_busy) begin
                if (!rx_sync[1]) begin
                    rx_busy <= 1'b1;
                    rx_bit  <= 4'd0;
                    rx_cnt  <= {1'b0, baud_div[15:1]};
                end
            end else begin
                if (rx_cnt == 16'd0) begin
                    rx_cnt <= baud_div - 16'd1;
                    if (rx_bit == 4'd0) begin
                        if (rx_sync[1]) begin
                            rx_busy <= 1'b0; // false start
                        end else begin
                            rx_bit <= 4'd1;
                        end
                    end else if (rx_bit <= 4'd8) begin
                        rx_shift <= {rx_sync[1], rx_shift[7:1]};
                        rx_bit   <= rx_bit + 4'd1;
                    end else begin
                        rx_data  <= rx_shift;
                        rx_valid <= 1'b1;
                        rx_busy  <= 1'b0;
                    end
                end else begin
                    rx_cnt <= rx_cnt - 16'd1;
                end
            end
        end
    end

    always @(*) begin
        case (addr[3:2])
            2'd1:    rdata = {24'd0, rx_data};
            2'd2:    rdata = {30'd0, rx_valid, tx_busy};
            2'd3:    rdata = {16'd0, baud_div};
            default: rdata = 32'd0;
        endcase
    end

endmodule
