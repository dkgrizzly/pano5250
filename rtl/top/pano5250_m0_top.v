// SPDX-License-Identifier: MIT
// Pano5250 — M0 synthesizable top-level wrapper
//
// Populates the Cell RAM with an IBM 5250 sign-on / M0 self-test banner after
// reset, exercising colors, reverse image, underline, column separator,
// non-display, and the OIA status line. External write port overrides after init.

module pano5250_m0_top #(
    parameter FONT_HEX = "build/font_8x16.hex"
) (
    input  wire        pix_clk,
    input  wire        rst,

    // Optional external cell RAM write override
    input  wire        ext_wr_en,
    input  wire [11:0] ext_wr_addr,
    input  wire [15:0] ext_wr_data,

    // Display configuration inputs
    input  wire        mode_timing,
    input  wire        mode_132,
    input  wire [1:0]  palette_sel,
    input  wire        scanline_en,

    // Video output
    output wire [7:0]  rgb_r,
    output wire [7:0]  rgb_g,
    output wire [7:0]  rgb_b,
    output wire        hsync_out,
    output wire        vsync_out,
    output wire        de_out,
    output wire        frame_tick,
    output reg         init_done
);

    // Boot-banner fill FSM: clears 25x80 cells and writes a self-test sign-on
    reg [11:0] init_addr;
    reg        init_wr_en;
    reg [15:0] init_wr_data;

    // Row/column decomposition via simple counters (no division)
    reg [4:0]  init_row;
    reg [6:0]  init_col;

    // Banner strings (stored as combinational lookup for minimal LUT footprint)
    function [7:0] banner_char;
        input [4:0] row_i;
        input [6:0] col_i;
        begin
            banner_char = 8'h20;
            if (row_i == 5'd1) begin
                case (col_i)
                    7'd25: banner_char = "P";
                    7'd26: banner_char = "A";
                    7'd27: banner_char = "N";
                    7'd28: banner_char = "O";
                    7'd29: banner_char = "5";
                    7'd30: banner_char = "2";
                    7'd31: banner_char = "5";
                    7'd32: banner_char = "0";
                    7'd34: banner_char = "-";
                    7'd36: banner_char = "I";
                    7'd37: banner_char = "B";
                    7'd38: banner_char = "M";
                    7'd40: banner_char = "5";
                    7'd41: banner_char = "2";
                    7'd42: banner_char = "5";
                    7'd43: banner_char = "0";
                    7'd44: banner_char = "/";
                    7'd45: banner_char = "3";
                    7'd46: banner_char = "1";
                    7'd47: banner_char = "7";
                    7'd48: banner_char = "9";
                    7'd49: banner_char = "/";
                    7'd50: banner_char = "3";
                    7'd51: banner_char = "4";
                    7'd52: banner_char = "8";
                    7'd53: banner_char = "8";
                    default: banner_char = 8'h20;
                endcase
            end else if (row_i == 5'd3) begin
                case (col_i)
                    7'd2:  banner_char = "M";
                    7'd3:  banner_char = "0";
                    7'd5:  banner_char = "R";
                    7'd6:  banner_char = "T";
                    7'd7:  banner_char = "L";
                    7'd9:  banner_char = "D";
                    7'd10: banner_char = "I";
                    7'd11: banner_char = "S";
                    7'd12: banner_char = "P";
                    7'd13: banner_char = "L";
                    7'd14: banner_char = "A";
                    7'd15: banner_char = "Y";
                    7'd17: banner_char = "O";
                    7'd18: banner_char = "K";
                    default: banner_char = 8'h20;
                endcase
            end else if (row_i == 5'd5) begin
                case (col_i)
                    7'd2:  banner_char = "P";
                    7'd3:  banner_char = "A";
                    7'd4:  banner_char = "S";
                    7'd5:  banner_char = "S";
                    7'd6:  banner_char = "W";
                    7'd7:  banner_char = "O";
                    7'd8:  banner_char = "R";
                    7'd9:  banner_char = "D";
                    7'd10: banner_char = ":";
                    default: banner_char = 8'h20;
                endcase
            end else if (row_i == 5'd24) begin
                case (col_i)
                    7'd1:  banner_char = 8'hA0; // System available icon
                    7'd3:  banner_char = "T";
                    7'd4:  banner_char = "N";
                    7'd5:  banner_char = "5";
                    7'd6:  banner_char = "2";
                    7'd7:  banner_char = "5";
                    7'd8:  banner_char = "0";
                    7'd9:  banner_char = "E";
                    7'd11: banner_char = "0";
                    7'd12: banner_char = "1";
                    7'd13: banner_char = "/";
                    7'd14: banner_char = "0";
                    7'd15: banner_char = "1";
                    default: banner_char = 8'h20;
                endcase
            end
        end
    endfunction

    function [7:0] banner_attr;
        input [4:0] row_i;
        input [6:0] col_i;
        begin
            // Default: Green (color 0), normal attributes
            banner_attr = 8'h00;
            if (row_i == 5'd1) begin
                // White + Reverse Image title bar
                banner_attr = 8'h09;
            end else if (row_i == 5'd3) begin
                // Turquoise status text with column separator on col 18
                banner_attr = (col_i == 7'd18) ? 8'h43 : 8'h03;
            end else if (row_i == 5'd5) begin
                // Password input field: Non-Display + Underline for cols 12..21
                if (col_i >= 7'd12 && col_i <= 7'd21)
                    banner_attr = 8'h90;
                else
                    banner_attr = 8'h01;
            end else if (row_i == 5'd24) begin
                // OIA white status line
                banner_attr = 8'h01;
            end
        end
    endfunction

    always @(posedge pix_clk) begin
        if (rst) begin
            init_addr    <= 12'd0;
            init_row     <= 5'd0;
            init_col     <= 7'd0;
            init_wr_en   <= 1'b1;
            init_wr_data <= 16'h0020;
            init_done    <= 1'b0;
        end else if (!init_done) begin
            init_wr_en   <= 1'b1;
            init_wr_data <= {banner_attr(init_row, init_col), banner_char(init_row, init_col)};

            if (init_addr == 12'd1999) begin
                init_done  <= 1'b1;
                init_wr_en <= 1'b0;
            end else begin
                init_addr <= init_addr + 12'd1;
                if (init_col == 7'd79) begin
                    init_col <= 7'd0;
                    init_row <= init_row + 5'd1;
                end else begin
                    init_col <= init_col + 7'd1;
                end
            end
        end else begin
            init_wr_en <= 1'b0;
        end
    end

    wire        mux_wr_en   = init_done ? ext_wr_en   : init_wr_en;
    wire [11:0] mux_wr_addr = init_done ? ext_wr_addr : init_addr;
    wire [15:0] mux_wr_data = init_done ? ext_wr_data : init_wr_data;

    pano5250_display #(
        .FONT_HEX (FONT_HEX)
    ) u_display (
        .pix_clk      (pix_clk),
        .rst          (rst),
        .wr_clk       (pix_clk),
        .wr_en        (mux_wr_en),
        .wr_addr      (mux_wr_addr),
        .wr_data      (mux_wr_data),
        .mode_timing  (mode_timing),
        .video_mode   (2'd0),
        .mode_132     (mode_132),
        .palette_sel  (palette_sel),
        .scanline_en  (scanline_en),
        .oia_rule_en  (1'b1),
        .split_en     (1'b0),
        .split_row    (5'd12),
        .cursor_en    (1'b1),
        .cursor_block (1'b0),
        .cursor_blink (1'b0),
        .cursor_row   (5'd5),
        .cursor_col   (8'd12),
        .mouse_en     (1'b0),
        .mouse_row    (5'd0),
        .mouse_col    (8'd0),
        .rgb_r        (rgb_r),
        .rgb_g        (rgb_g),
        .rgb_b        (rgb_b),
        .hsync_out    (hsync_out),
        .vsync_out    (vsync_out),
        .de_out       (de_out),
        .frame_tick   (frame_tick)
    );

endmodule
