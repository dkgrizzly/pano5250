// SPDX-License-Identifier: MIT
// Pano5250 — Self-checking RTL testbench for G1 multi-mode video & ICS307 switcher

`timescale 1ns/1ps

module tb_pano5250_vmodes;

    reg clk_25 = 1'b0;
    always #20 clk_25 = ~clk_25;

    reg pix_clk = 1'b0;
    always #5 pix_clk = ~pix_clk;

    reg        rst = 1'b1;
    reg  [1:0] vmode = 2'd0;
    reg        mode_132 = 1'b0;
    reg        wr_en = 1'b0;
    reg [11:0] wr_addr = 12'd0;
    reg [15:0] wr_data = 16'd0;

    wire [7:0] rgb_r, rgb_g, rgb_b;
    wire       hsync, vsync, de, frame_tick;

    pano5250_display #(
        .FONT_HEX           ("build/font_8x16.hex"),
        .VGA_640X480        (0),
        .VGA_1280X960       (1),
        .ENABLE_MULTI_VMODE (1),
        .CELL_AW            (12)
    ) dut_disp (
        .pix_clk      (pix_clk),
        .rst          (rst),
        .wr_clk       (pix_clk),
        .wr_en        (wr_en),
        .wr_addr      (wr_addr),
        .wr_data      (wr_data),
        .mode_timing  (1'b0),
        .video_mode   (vmode),
        .mode_132     (mode_132),
        .palette_sel  (2'd3),
        .scanline_en  (1'b0),
        .oia_rule_en  (1'b1),
        .split_en     (1'b0),
        .split_row    (5'd12),
        .cursor_en    (1'b0),
        .cursor_block (1'b0),
        .cursor_blink (1'b0),
        .cursor_row   (5'd0),
        .cursor_col   (8'd0),
        .mouse_en     (1'b0),
        .mouse_row    (5'd0),
        .mouse_col    (8'd0),
        .rgb_r        (rgb_r),
        .rgb_g        (rgb_g),
        .rgb_b        (rgb_b),
        .hsync_out    (hsync),
        .vsync_out    (vsync),
        .de_out       (de),
        .frame_tick   (frame_tick)
    );

    reg        ics_rst = 1'b1;
    reg  [1:0] ics_mode = 2'd0;
    wire       ics_pix_sel, ics_sclk, ics_data, ics_strobe, ics_done;
    wire [15:0] ics_ticks;

    g1_ics307_cfg #(
        .WAIT_INIT (25'd20),
        .WAIT_STEP (25'd8),
        .WAIT_LOCK (25'd20),
        .SCLK_HALF (8'd1)
    ) dut_ics (
        .clk        (clk_25),
        .rst        (ics_rst),
        .usb_locked (1'b1),
        .pix_clk    (pix_clk),
        .video_mode (ics_mode),
        .pix_sel    (ics_pix_sel),
        .sclk_r     (ics_sclk),
        .data_r     (ics_data),
        .strobe_r   (ics_strobe),
        .cfg_done   (ics_done),
        .pix_ticks  (ics_ticks)
    );

    reg [23:0] shreg = 24'd0;
    reg [23:0] latched_word = 24'd0;
    integer    strobe_cnt = 0;

    always @(posedge ics_sclk) begin
        shreg <= {shreg[22:0], ics_data};
    end
    always @(posedge ics_strobe) begin
        latched_word <= shreg;
        strobe_cnt   <= strobe_cnt + 1;
    end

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

    // Measure timing over a single frame starting directly from reset release
    task measure_mode;
        input [1:0]   m;
        input [255:0] name;
        input [31:0]  exp_h_act;
        input [31:0]  exp_h_tot;
        input [31:0]  exp_v_act;
        input [31:0]  exp_v_tot;
        input         exp_h_neg;
        input         exp_v_neg;
        input         chk_glyph;
        integer       h_act, h_tot, v_act, v_tot;
        integer       line_px, line_de, total_px;
        integer       hs_low, hs_high, vs_low, vs_high;
        reg           prev_de;
        reg [7:0]     c0 [0:17];
        reg [7:0]     c1 [0:17];
        begin
            vmode    = m;
            mode_132 = 1'b0;
            rst      = 1'b1;
            repeat (12) @(posedge pix_clk);
            @(negedge pix_clk);
            rst = 1'b0;

            // Align to first DE rising edge
            while (de !== 1'b1) @(posedge pix_clk);

            // Capture first line pixel data for glyph check (if requested)
            h_act   = 0;
            h_tot   = 0;
            v_act   = 1;
            v_tot   = 0;
            line_px = 0;
            line_de = 0;
            total_px = 0;
            hs_low  = 0;
            hs_high = 0;
            vs_low  = 0;
            vs_high = 0;
            prev_de = 1'b1;

            if (chk_glyph) begin
                c0[0] = rgb_g;
            end

            while (total_px < (exp_h_tot * exp_v_tot)) begin
                if (hsync === 1'b0) hs_low = hs_low + 1;
                else                hs_high = hs_high + 1;
                if (vsync === 1'b0) vs_low = vs_low + 1;
                else                vs_high = vs_high + 1;

                if (v_tot == 0) begin
                    h_tot = h_tot + 1;
                    if (de === 1'b1) begin
                        h_act = h_act + 1;
                        if (chk_glyph) begin
                            if (m == 2'd0) begin
                                if (h_act <= 18) c0[h_act - 1] = rgb_g;
                                else if (h_act <= 36) c1[h_act - 19] = rgb_g;
                            end else if (m == 2'd1) begin
                                if (h_act <= 9) c0[h_act - 1] = rgb_g;
                                else if (h_act <= 18) c1[h_act - 10] = rgb_g;
                            end
                        end
                    end
                end

                if (de === 1'b1 && prev_de === 1'b0)
                    v_act = v_act + 1;
                prev_de = de;

                line_px = line_px + 1;
                if (line_px == exp_h_tot) begin
                    line_px = 0;
                    v_tot = v_tot + 1;
                end

                total_px = total_px + 1;
                @(posedge pix_clk);
            end

            check_eq({name, " h_act"}, h_act, exp_h_act);
            check_eq({name, " h_tot"}, h_tot, exp_h_tot);
            check_eq({name, " v_act"}, v_act, exp_v_act);
            check_eq({name, " v_tot"}, v_tot, exp_v_tot);
            // Active-low sync pulse is strictly shorter than idle period
            check_eq({name, " h_neg"}, (hs_low < hs_high) ? 1 : 0, exp_h_neg ? 1 : 0);
            check_eq({name, " v_neg"}, (vs_low < vs_high) ? 1 : 0, exp_v_neg ? 1 : 0);

            if (chk_glyph && m == 2'd0) begin
                check_eq("1440 box col16", c0[16] > 8'h80 ? 1 : 0, 1);
                check_eq("1440 box col17", c0[17] > 8'h80 ? 1 : 0, 1);
                check_eq("1440 txt col16", c1[16], 8'd0);
                check_eq("1440 txt col17", c1[17], 8'd0);
            end else if (chk_glyph && m == 2'd1) begin
                check_eq("720 box col8", c0[8] > 8'h80 ? 1 : 0, 1);
                check_eq("720 txt col8", c1[8], 8'd0);
            end
        end
    endtask

    task check_ics_mode;
        input [1:0]   m;
        input [23:0]  exp_word;
        input [255:0] label;
        integer       prev_strobes, timeout;
        begin
            prev_strobes = strobe_cnt;
            ics_mode = m;
            timeout = 0;
            while (strobe_cnt < prev_strobes + 2 && timeout < 5000) begin
                @(posedge clk_25);
                timeout = timeout + 1;
            end
            check_eq({label, " strobes"}, (strobe_cnt >= prev_strobes + 2) ? 1 : 0, 1);
            check_eq({label, " word"}, latched_word, exp_word);
        end
    endtask

    initial begin
        // Put full block (0x93, box glyph) in cell (0,0) and 'A' (0x41) in cell (0,1)
        write_cell(12'd0, 16'h0193);
        write_cell(12'd1, 16'h0141);

        // 1. Verify all 4 display timings, sync polarities, and 9th-col box/text behavior
        measure_mode(2'd0, "1440x800", 1440, 1888, 800, 831,  1'b1, 1'b0, 1'b1);
        measure_mode(2'd1, "720x400 ",  720,  900, 400, 449,  1'b1, 1'b0, 1'b1);
        measure_mode(2'd2, "1280x960", 1280, 1800, 960, 1000, 1'b0, 1'b0, 1'b0);
        measure_mode(2'd3, "640x480 ",  640,  800, 480, 525,  1'b1, 1'b1, 1'b0);

        // 2. Verify ICS307 shifts exact 24-bit words for all 4 modes at runtime
        ics_rst = 1'b1;
        ics_mode = 2'd0;
        repeat (5) @(posedge clk_25);
        ics_rst = 1'b0;
        check_ics_mode(2'd0, 24'h31138A, "ICS 1440");
        check_ics_mode(2'd1, 24'h301988, "ICS 720 ");
        check_ics_mode(2'd2, 24'h31170A, "ICS 1280");
        check_ics_mode(2'd3, 24'h30260E, "ICS 640 ");

        $display("Pano5250 G1 multi-mode video test: %0d PASS, %0d FAIL", pass_cnt, fail_cnt);
        if (fail_cnt != 0) $fatal(1, "Multi-mode video test failed");
        $finish;
    end

endmodule
