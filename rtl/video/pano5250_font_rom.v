// SPDX-License-Identifier: MIT
// Pano5250 — Synchronous 8x16 monochrome font ROM (4096 x 8-bit)

module pano5250_font_rom #(
    parameter FONT_HEX = "build/font_8x16.hex"
) (
    input  wire       clk,
    input  wire [7:0] glyph_idx,
    input  wire [3:0] glyph_row,
    output reg  [7:0] glyph_bits
);

    reg [7:0] mem [0:4095];

    initial begin
        $readmemh(FONT_HEX, mem);
    end

    always @(posedge clk) begin
        glyph_bits <= mem[{glyph_idx, glyph_row}];
    end

endmodule
