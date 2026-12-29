// SPDX-License-Identifier: MIT
// Pano5250 — Clean-room 64-bit cycle timer and GPIO peripheral
//
// Register map:
//   +0x00 CYCLES_LO  Read-only lower 32 bits of cycle counter
//   +0x04 CYCLES_HI  Read-only upper 32 bits of cycle counter
//   +0x08 GPIO_OUT   Read/write 32-bit output port
//   +0x0C GPIO_IN    Read-only 32-bit input port

module pano5250_timer (
    input  wire        clk,
    input  wire        rst,

    input  wire        sel,
    input  wire [3:0]  addr,
    input  wire        we,
    input  wire [31:0] wdata,
    output reg  [31:0] rdata,

    output reg  [31:0] gpio_out,
    input  wire [31:0] gpio_in
);

    reg [63:0] cycles;
    wire _unused_ok = |addr[1:0];

    always @(posedge clk) begin
        if (rst) begin
            cycles   <= 64'd0;
            gpio_out <= 32'd0;
        end else begin
            cycles <= cycles + 64'd1;
            if (sel && we && (addr[3:2] == 2'd2)) begin
                gpio_out <= wdata;
            end
        end
    end

    always @(*) begin
        case (addr[3:2])
            2'd0:    rdata = cycles[31:0];
            2'd1:    rdata = cycles[63:32];
            2'd2:    rdata = gpio_out;
            2'd3:    rdata = gpio_in;
            default: rdata = 32'd0;
        endcase
    end

endmodule
