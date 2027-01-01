// SPDX-License-Identifier: MIT
// Pano5250 — Self-checking Icarus Verilog testbench for M0 RTL display engine

`timescale 1ns/1ps

module tb_pano5250_m0;

    reg pix_clk = 1'b0;
    always #4 pix_clk = ~pix_clk;

    reg         rst = 1'b1;
    reg         wr_en = 1'b0;
    reg  [11:0] wr_addr = 12'd0;
    reg  [15:0] wr_data = 16'd0;
    reg         mode_timing = 1'b0;
    reg         mode_132 = 1'b0;
    reg  [1:0]  palette_sel = 2'd0;
    reg         scanline_en = 1'b0;
    reg         oia_rule_en = 1'b1;
    reg         split_en = 1'b0;
    reg  [4:0]  split_row = 5'd12;
    reg         cursor_en = 1'b0;
    reg         cursor_block = 1'b1;
    reg         cursor_blink = 1'b0;
    reg  [4:0]  cursor_row = 5'd0;
    reg  [7:0]  cursor_col = 8'd0;

    wire [7:0]  rgb_r, rgb_g, rgb_b;
    wire        hsync_out, vsync_out, de_out, frame_tick;

    pano5250_display #(
        .FONT_HEX ("build/font_8x16.hex")
    ) dut (
        .pix_clk      (pix_clk),
        .rst          (rst),
        .wr_clk       (pix_clk),
        .wr_en        (wr_en),
        .wr_addr      (wr_addr),
        .wr_data      (wr_data),
        .mode_timing  (mode_timing),
        .video_mode   (2'd0),
        .mode_132     (mode_132),
        .palette_sel  (palette_sel),
        .scanline_en  (scanline_en),
        .oia_rule_en  (oia_rule_en),
        .split_en     (split_en),
        .split_row    (split_row),
        .cursor_en    (cursor_en),
        .cursor_block (cursor_block),
        .cursor_blink (cursor_blink),
        .cursor_row   (cursor_row),
        .cursor_col   (cursor_col),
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

    // M0 top boot-banner verification instance
    wire [7:0] top_r, top_g, top_b;
    wire       top_hs, top_vs, top_de, top_ft, top_init_done;

    pano5250_m0_top #(
        .FONT_HEX ("build/font_8x16.hex")
    ) dut_top (
        .pix_clk     (pix_clk),
        .rst         (rst),
        .ext_wr_en   (1'b0),
        .ext_wr_addr (12'd0),
        .ext_wr_data (16'd0),
        .mode_timing (1'b0),
        .mode_132    (1'b0),
        .palette_sel (2'd0),
        .scanline_en (1'b0),
        .rgb_r       (top_r),
        .rgb_g       (top_g),
        .rgb_b       (top_b),
        .hsync_out   (top_hs),
        .vsync_out   (top_vs),
        .de_out      (top_de),
        .frame_tick  (top_ft),
        .init_done   (top_init_done)
    );

    integer pass_cnt = 0;
    integer fail_cnt = 0;

    task check_eq;
        input [255:0] label;
        input [31:0]  got;
        input [31:0]  exp;
        begin
            if (got === exp) begin
                pass_cnt = pass_cnt + 1;
            end else begin
                $display("FAIL [%0s]: got 0x%0h (%0d), expected 0x%0h (%0d)",
                         label, got, got, exp, exp);
                fail_cnt = fail_cnt + 1;
            end
        end
    endtask

    task write_cell;
        input [11:0] addr;
        input [15:0] data;
        begin
            @(negedge pix_clk);
            wr_en   = 1'b1;
            wr_addr = addr;
            wr_data = data;
            @(posedge pix_clk);
            @(negedge pix_clk);
            wr_en   = 1'b0;
        end
    endtask

    // Track output pixel coordinates using de_out transitions
    reg        prev_de = 1'b0;
    integer    out_x = 0;
    integer    out_y = 0;
    integer    active_px_frame = 0;
    integer    active_lines_frame = 0;
    integer    hsync_high_cnt = 0;
    integer    vsync_high_cnt = 0;

    // Sampled pixel captures for frame checks
    reg [23:0] px_a_green_fg;
    reg [23:0] px_a_red_fg;
    reg [23:0] px_a_ri_bg;
    reg [23:0] px_a_ri_fg;
    reg [23:0] px_a_ul_bar;
    reg [23:0] px_a_nd_fg;
    reg [23:0] px_a_cs_dot;
    reg [23:0] px_cur_block;
    reg [23:0] px_cur_ul_top;
    reg [23:0] px_cur_ul_bot;
    reg [23:0] px_scan_even;
    reg [23:0] px_scan_odd;
    reg [23:0] px_pal_green;
    reg [23:0] px_pal_amber;
    reg [23:0] px_oia_rule_132;
    reg [23:0] px_132_last_fg;
    integer    top_lit_px = 0;

    integer    test_phase = 0;

    always @(posedge pix_clk) begin
        if (rst) begin
            prev_de            <= 1'b0;
            out_x              <= 0;
            out_y              <= 0;
            active_px_frame    <= 0;
            active_lines_frame <= 0;
            hsync_high_cnt     <= 0;
            vsync_high_cnt     <= 0;
        end else begin
            prev_de <= de_out;
            if (hsync_out) hsync_high_cnt <= hsync_high_cnt + 1;
            if (vsync_out) vsync_high_cnt <= vsync_high_cnt + 1;

            if (top_de && (top_r != 8'd0 || top_g != 8'd0 || top_b != 8'd0))
                top_lit_px <= top_lit_px + 1;

            if (de_out) begin
                active_px_frame <= active_px_frame + 1;

                // Capture specific pixels based on current test phase
                if (test_phase == 1) begin
                    // 25x80 at 1280x1024: X_OFF=0, Y_OFF=112, cell 16x32
                    // 'A' bitmap has '#' at glyph row 6, cols 1..6 (sub_x=2..13, sub_y=12..13)
                    // Row 0 col 0: 'A' Green normal (0x0041)
                    if (out_y == 124 && out_x == 6)   px_a_green_fg <= {rgb_r, rgb_g, rgb_b};
                    // Row 0 col 1: 'A' Red normal (0x0241)
                    if (out_y == 124 && out_x == 22)  px_a_red_fg   <= {rgb_r, rgb_g, rgb_b};
                    // Row 0 col 2: 'A' Green Reverse Image (0x0841)
                    if (out_y == 112 && out_x == 32)  px_a_ri_fg    <= {rgb_r, rgb_g, rgb_b}; // bg->green
                    if (out_y == 124 && out_x == 38)  px_a_ri_bg    <= {rgb_r, rgb_g, rgb_b}; // glyph->black
                    // Row 0 col 3: ' ' Green Underline (0x1020), glyph row 14 => sub_y=28
                    if (out_y == 140 && out_x == 52)  px_a_ul_bar   <= {rgb_r, rgb_g, rgb_b};
                    // Row 0 col 4: 'A' Green Non-Display (0x8041)
                    if (out_y == 124 && out_x == 70)  px_a_nd_fg    <= {rgb_r, rgb_g, rgb_b};
                    // Row 0 col 5: ' ' Green Col Separator (0x4020), sub_x=0, glyph row 14 => sub_y=28
                    if (out_y == 140 && out_x == 80)  px_a_cs_dot   <= {rgb_r, rgb_g, rgb_b};
                    // Row 0 col 6: Block cursor on space (0x0020)
                    if (out_y == 114 && out_x == 98)  px_cur_block  <= {rgb_r, rgb_g, rgb_b};
                end else if (test_phase == 2) begin
                    // Phase 2: Palette = 5251 Green, Scanline = 1, Underline cursor at row 0 col 6
                    if (out_y == 124 && out_x == 22)  px_pal_green  <= {rgb_r, rgb_g, rgb_b}; // Red->Green P39
                    if (out_y == 124 && out_x == 6)   px_scan_even  <= {rgb_r, rgb_g, rgb_b}; // sub_y=12
                    if (out_y == 125 && out_x == 6)   px_scan_odd   <= {rgb_r, rgb_g, rgb_b}; // sub_y=13
                    if (out_y == 120 && out_x == 98)  px_cur_ul_top <= {rgb_r, rgb_g, rgb_b}; // row 4 off
                    if (out_y == 140 && out_x == 98)  px_cur_ul_bot <= {rgb_r, rgb_g, rgb_b}; // row 14 on
                end else if (test_phase == 3) begin
                    // Phase 3: 28x132 at 1280x1024: X_OFF=46, Y_OFF=64, cell 9x32, Amber palette
                    // OIA row 27 top rule: y = 64 + 27*32 = 928, x = 46
                    if (out_y == 928 && out_x == 46)  px_oia_rule_132 <= {rgb_r, rgb_g, rgb_b};
                    // Last cell row 27 col 131: x = 46 + 131*9 = 1225, y = 928 + 12 = 940
                    // 'A' glyph row 6 col 3 => x = 1225 + 3 = 1228
                    if (out_y == 940 && out_x == 1228) px_132_last_fg <= {rgb_r, rgb_g, rgb_b};
                    if (out_y == 940 && out_x == 1228) px_pal_amber   <= {rgb_r, rgb_g, rgb_b};
                end

                out_x <= out_x + 1;
            end else if (prev_de && !de_out) begin
                out_x              <= 0;
                out_y              <= out_y + 1;
                active_lines_frame <= active_lines_frame + 1;
            end
        end
    end

    task wait_frame_end;
        begin
            @(posedge frame_tick);
            // Wait a few cycles for pipeline to flush
            repeat (10) @(posedge pix_clk);
        end
    endtask

    integer i;
    integer hsync_1680_cnt;
    integer vsync_1680_cnt;
    integer active_1680_px;
    integer active_1680_ln;

    initial begin
        // Reset
        repeat (10) @(posedge pix_clk);
        rst = 1'b0;

        // Wait for M0 top init FSM (2000 cycles)
        wait (top_init_done === 1'b1);
        pass_cnt = pass_cnt + 1;

        // Clear a small area and populate Phase 1 test cells in DUT
        for (i = 0; i < 16; i = i + 1)
            write_cell(i[11:0], 16'h0020);
        write_cell(12'd0, 16'h0041); // 'A' Green
        write_cell(12'd1, 16'h0241); // 'A' Red
        write_cell(12'd2, 16'h0841); // 'A' Green Reverse Image
        write_cell(12'd3, 16'h1020); // ' ' Green Underline
        write_cell(12'd4, 16'h8041); // 'A' Green Non-Display
        write_cell(12'd5, 16'h4020); // ' ' Green Column Separator
        write_cell(12'd6, 16'h0020); // ' ' Green (cursor test)

        // Reset cleanly before Frame 1 so counters start at (0,0)
        rst = 1'b1;
        repeat (4) @(posedge pix_clk);
        // Phase 1: 1280x1024, 25x80, 7-Color, block cursor at (0,6)
        mode_timing  = 1'b0;
        mode_132     = 1'b0;
        palette_sel  = 2'd0;
        scanline_en  = 1'b0;
        cursor_en    = 1'b1;
        cursor_block = 1'b1;
        cursor_row   = 5'd0;
        cursor_col   = 8'd6;
        test_phase   = 1;
        rst = 1'b0;

        wait_frame_end();

        $display("--- Phase 1: 1280x1024 25x80 Timing & Attributes ---");
        check_eq("1280x1024 active px",    active_px_frame,    1280 * 1024);
        check_eq("1280x1024 active lines", active_lines_frame, 1024);
        check_eq("A Green FG",             px_a_green_fg,      24'h20_E8_40);
        check_eq("A Red FG",               px_a_red_fg,        24'hFF_38_38);
        check_eq("A RI FG->BG",            px_a_ri_fg,         24'h20_E8_40);
        check_eq("A RI Glyph->Black",      px_a_ri_bg,         24'h00_00_00);
        check_eq("Underline Bar",          px_a_ul_bar,        24'h20_E8_40);
        check_eq("Non-Display Hidden",     px_a_nd_fg,         24'h00_00_00);
        check_eq("Column Separator Dot",   px_a_cs_dot,        24'h20_E8_40);
        check_eq("Block Cursor",           px_cur_block,       24'h20_E8_40);
        if (top_lit_px > 500) begin
            pass_cnt = pass_cnt + 1;
        end else begin
            $display("FAIL [M0 top banner lit px]: got %0d (expected > 500)", top_lit_px);
            fail_cnt = fail_cnt + 1;
        end

        // Phase 2: 5251 Green Phosphor, Scanline dimming, Underline cursor
        rst = 1'b1;
        repeat (4) @(posedge pix_clk);
        palette_sel  = 2'd1;
        scanline_en  = 1'b1;
        cursor_block = 1'b0;
        test_phase   = 2;
        rst = 1'b0;

        wait_frame_end();

        $display("--- Phase 2: 5251 Green, Scanlines & Underline Cursor ---");
        check_eq("5251 Red->Green P39",    px_pal_green,  24'h32_FF_60);
        check_eq("Scanline Even (full)",   px_scan_even,  24'h24_F0_50);
        check_eq("Scanline Odd (50%)",     px_scan_odd,   24'h12_78_28);
        check_eq("UL Cursor Top Off",      px_cur_ul_top, 24'h00_00_00);
        check_eq("UL Cursor Bot On",       px_cur_ul_bot, 24'h24_F0_50);

        // Phase 3: 28x132 mode with OIA row 27 col 131 + Amber palette
        // Address = 27 * 132 + 131 = 3695
        write_cell(12'd3695, 16'h0041); // 'A' Amber at row 27 col 131
        rst = 1'b1;
        repeat (4) @(posedge pix_clk);
        mode_132    = 1'b1;
        palette_sel = 2'd2;
        scanline_en = 1'b0;
        cursor_en   = 1'b0;
        oia_rule_en = 1'b1;
        test_phase  = 3;
        rst = 1'b0;

        wait_frame_end();

        $display("--- Phase 3: 28x132 OIA & Amber Phosphor ---");
        check_eq("28x132 OIA Rule Line",   px_oia_rule_132, 24'hFF_B0_20);
        check_eq("28x132 Row27 Col131 A",  px_132_last_fg,  24'hFF_B0_20);

        // Phase 4: 1680x1050@60Hz timing verification (negative HSYNC)
        rst = 1'b1;
        repeat (4) @(posedge pix_clk);
        mode_timing = 1'b1;
        test_phase  = 4;
        rst = 1'b0;

        wait_frame_end();

        active_1680_px = active_px_frame;
        active_1680_ln = active_lines_frame;
        $display("--- Phase 4: 1680x1050@60Hz Timing ---");
        check_eq("1680x1050 active px",    active_1680_px, 1680 * 1050);
        check_eq("1680x1050 active lines", active_1680_ln, 1050);
        // Negative HSYNC should be high for most of the frame
        if (hsync_high_cnt > (1680 * 1050)) begin
            pass_cnt = pass_cnt + 1;
        end else begin
            $display("FAIL [1680x1050 negative HSYNC polarity]: high_cnt=%0d", hsync_high_cnt);
            fail_cnt = fail_cnt + 1;
        end

        $display("=============================================");
        $display("Pano5250 M0 Testbench: %0d PASS, %0d FAIL", pass_cnt, fail_cnt);
        $display("=============================================");
        if (fail_cnt != 0) $fatal(1, "M0 testbench failed");
        $finish;
    end

endmodule
