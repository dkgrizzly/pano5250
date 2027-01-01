// SPDX-License-Identifier: MIT
// Pano5250 — Dedicated RTL IBM 5250 / 3179 / 3488 character display engine
//
// Features:
//   - Fixed 1280x1024@60Hz (G2) and 1680x1050@60Hz (DZ22-2) timings
//   - Optional multi-mode (G1): 0=1440x800@60, 1=720x400@70, 2=1280x960@60, 3=640x480@60
//   - 25x80 (18x32 / 16x32 / 9x16 / 8x16 cells) and 28x132 (9x32 cells) with OIA row
//   - Cell word: {ND, CS, BL, UL, RI, color[2:0], glyph[7:0]}
//   - Palettes: 3179/3488 7-Color, 5251 Green P39, Amber Phosphor, Mono White
//   - Hardware cursor (block/underline, steady/blink), OIA rule, split bar,
//     and toggleable CRT scanline dimming
//
// Pipeline latency from internal timing generator to RGB/sync outputs: 4 cycles.

module pano5250_display #(
    parameter FONT_HEX           = "build/font_8x16.hex",
    parameter VGA_640X480        = 0,
    parameter VGA_1280X960       = 0,
    parameter ENABLE_MULTI_VMODE = 0,
    parameter CELL_AW            = 12
) (
    input  wire        pix_clk,
    input  wire        rst,

    // Cell RAM write port (SoC / testbench side)
    input  wire        wr_clk,
    input  wire        wr_en,
    input  wire [11:0] wr_addr,
    input  wire [15:0] wr_data,

    // Display configuration
    input  wire        mode_timing,   // 0: 1280x1024@60Hz, 1: 1680x1050@60Hz
    input  wire [1:0]  video_mode,    // ENABLE_MULTI_VMODE: 0=1440x800, 1=720x400, 2=1280x960, 3=640x480
    input  wire        mode_132,      // 0: 25x80, 1: 28x132
    input  wire [1:0]  palette_sel,   // 0: 7-color, 1: green, 2: amber, 3: white
    input  wire        scanline_en,   // 1: dim odd doubled scanlines by 50%
    input  wire        oia_rule_en,   // 1: horizontal rule above OIA row
    input  wire        split_en,      // 1: horizontal divider at split_row
    input  wire [4:0]  split_row,

    // Hardware cursor
    input  wire        cursor_en,
    input  wire        cursor_block,  // 1: full block, 0: underline (rows 13-15)
    input  wire        cursor_blink,
    input  wire [4:0]  cursor_row,
    input  wire [7:0]  cursor_col,

    // Separate hardware mouse cursor (cell border highlight)
    input  wire        mouse_en,
    input  wire [4:0]  mouse_row,
    input  wire [7:0]  mouse_col,

    // Video outputs (RGB888 + sync/DE)
    output reg  [7:0]  rgb_r,
    output reg  [7:0]  rgb_g,
    output reg  [7:0]  rgb_b,
    output reg         hsync_out,
    output reg         vsync_out,
    output reg         de_out,
    output wire        frame_tick
);

    // ------------------------------------------------------------------
    // 1. Timing generator
    // ------------------------------------------------------------------
    wire [11:0] h_cnt;
    wire [11:0] v_cnt;
    wire        hsync_raw;
    wire        vsync_raw;
    wire        de_raw;

    pano5250_timing #(
        .VGA_640X480        (VGA_640X480),
        .VGA_1280X960       (VGA_1280X960),
        .ENABLE_MULTI_VMODE (ENABLE_MULTI_VMODE)
    ) u_timing (
        .clk         (pix_clk),
        .rst         (rst),
        .mode_timing (mode_timing),
        .video_mode  (video_mode),
        .h_cnt       (h_cnt),
        .v_cnt       (v_cnt),
        .hsync       (hsync_raw),
        .vsync       (vsync_raw),
        .de          (de_raw),
        .frame_tick  (frame_tick)
    );

    // Blink phase (~1.875 Hz toggle at 60 Hz refresh)
    reg [4:0] blink_cnt;
    reg       blink_phase;

    always @(posedge pix_clk) begin
        if (rst) begin
            blink_cnt   <= 5'd0;
            blink_phase <= 1'b0;
        end else if (frame_tick) begin
            if (blink_cnt == 5'd15) begin
                blink_cnt   <= 5'd0;
                blink_phase <= ~blink_phase;
            end else begin
                blink_cnt <= blink_cnt + 5'd1;
            end
        end
    end

    // ------------------------------------------------------------------
    // 2. Grid geometry (pre-registered in multi-mode for 108 MHz closure)
    // ------------------------------------------------------------------
    wire [11:0] h_act;
    wire [11:0] h_sync_s;
    wire [11:0] h_sync_e;
    wire [11:0] v_act;
    wire [11:0] v_sync_s;
    wire [11:0] v_sync_e;
    wire        h_pol_neg;
    wire        v_pol_neg;
    wire [11:0] x_off;
    wire [11:0] x_end;
    wire [11:0] y_off;
    wire [11:0] y_end;
    wire [4:0]  sub_x_max;
    wire [4:0]  sub_y_max;
    wire [11:0] row_stride;
    wire [4:0]  oia_row;
    wire        is_1x_y;
    wire        is_oia_gap;
    wire [1:0]  cell_style; // 0: 18x32, 1: 9x16/9x32, 2: 16x32 legacy, 3: 8x16

    generate
        if (ENABLE_MULTI_VMODE == 1) begin : gen_multi_geom
            (* ASYNC_REG = "TRUE" *) reg [1:0] vm_s0 = 2'd0;
            (* ASYNC_REG = "TRUE" *) reg [1:0] vm_s1 = 2'd0;
            (* ASYNC_REG = "TRUE" *) reg       m132_s0 = 1'b0;
            (* ASYNC_REG = "TRUE" *) reg       m132_s1 = 1'b0;

            reg [11:0] h_act_r      = 12'd1440;
            reg [11:0] h_sync_s_r   = 12'd1520;
            reg [11:0] h_sync_e_r   = 12'd1664;
            reg [11:0] v_act_r      = 12'd800;
            reg [11:0] v_sync_s_r   = 12'd803;
            reg [11:0] v_sync_e_r   = 12'd813;
            reg        h_pol_neg_r  = 1'b1;
            reg        v_pol_neg_r  = 1'b0;
            reg [11:0] x_off_r      = 12'd0;
            reg [11:0] x_end_r      = 12'd1440;
            reg [11:0] y_off_r      = 12'd0;
            reg [11:0] y_end_r      = 12'd800;
            reg [4:0]  sub_x_max_r  = 5'd17;
            reg [4:0]  sub_y_max_r  = 5'd31;
            reg [11:0] row_stride_r = 12'd80;
            reg [4:0]  oia_row_r    = 5'd24;
            reg        is_1x_y_r    = 1'b0;
            reg        is_oia_gap_r = 1'b0;
            reg [1:0]  cell_style_r = 2'd0;

            always @(posedge pix_clk) begin
                vm_s0   <= video_mode;
                vm_s1   <= vm_s0;
                m132_s0 <= mode_132;
                m132_s1 <= m132_s0;

                case (vm_s1)
                    2'd1: begin // 720x400@70Hz (9x16, 25x80)
                        h_act_r      <= 12'd720;
                        h_sync_s_r   <= 12'd738;
                        h_sync_e_r   <= 12'd846;
                        v_act_r      <= 12'd400;
                        v_sync_s_r   <= 12'd412;
                        v_sync_e_r   <= 12'd414;
                        h_pol_neg_r  <= 1'b1;
                        v_pol_neg_r  <= 1'b0;
                        x_off_r      <= 12'd0;
                        x_end_r      <= 12'd720;
                        y_off_r      <= 12'd0;
                        y_end_r      <= 12'd400;
                        sub_x_max_r  <= 5'd8;
                        sub_y_max_r  <= 5'd15;
                        row_stride_r <= 12'd80;
                        oia_row_r    <= 5'd24;
                        is_1x_y_r    <= 1'b1;
                        is_oia_gap_r <= 1'b0;
                        cell_style_r <= 2'd1;
                    end
                    2'd2: begin // 1280x960@60Hz (16x32 25x80 / 9x32 28x132, 4-line OIA gap)
                        h_act_r      <= 12'd1280;
                        h_sync_s_r   <= 12'd1376;
                        h_sync_e_r   <= 12'd1488;
                        v_act_r      <= 12'd960;
                        v_sync_s_r   <= 12'd961;
                        v_sync_e_r   <= 12'd964;
                        h_pol_neg_r  <= 1'b0;
                        v_pol_neg_r  <= 1'b0;
                        is_1x_y_r    <= 1'b0;
                        is_oia_gap_r <= 1'b1;
                        sub_y_max_r  <= 5'd31;
                        if (m132_s1) begin
                            x_off_r      <= 12'd46;
                            x_end_r      <= 12'd1234;
                            y_off_r      <= 12'd30;
                            y_end_r      <= 12'd930;
                            sub_x_max_r  <= 5'd8;
                            row_stride_r <= 12'd132;
                            oia_row_r    <= 5'd27;
                            cell_style_r <= 2'd1;
                        end else begin
                            x_off_r      <= 12'd0;
                            x_end_r      <= 12'd1280;
                            y_off_r      <= 12'd78;
                            y_end_r      <= 12'd882;
                            sub_x_max_r  <= 5'd15;
                            row_stride_r <= 12'd80;
                            oia_row_r    <= 5'd24;
                            cell_style_r <= 2'd2;
                        end
                    end
                    2'd3: begin // 640x480@60Hz (8x16, 25x80)
                        h_act_r      <= 12'd640;
                        h_sync_s_r   <= 12'd656;
                        h_sync_e_r   <= 12'd752;
                        v_act_r      <= 12'd480;
                        v_sync_s_r   <= 12'd490;
                        v_sync_e_r   <= 12'd492;
                        h_pol_neg_r  <= 1'b1;
                        v_pol_neg_r  <= 1'b1;
                        x_off_r      <= 12'd0;
                        x_end_r      <= 12'd640;
                        y_off_r      <= 12'd40;
                        y_end_r      <= 12'd440;
                        sub_x_max_r  <= 5'd7;
                        sub_y_max_r  <= 5'd15;
                        row_stride_r <= 12'd80;
                        oia_row_r    <= 5'd24;
                        is_1x_y_r    <= 1'b1;
                        is_oia_gap_r <= 1'b0;
                        cell_style_r <= 2'd3;
                    end
                    default: begin // 1440x800@60Hz CVT (18x32, 25x80)
                        h_act_r      <= 12'd1440;
                        h_sync_s_r   <= 12'd1520;
                        h_sync_e_r   <= 12'd1664;
                        v_act_r      <= 12'd800;
                        v_sync_s_r   <= 12'd803;
                        v_sync_e_r   <= 12'd813;
                        h_pol_neg_r  <= 1'b1;
                        v_pol_neg_r  <= 1'b0;
                        x_off_r      <= 12'd0;
                        x_end_r      <= 12'd1440;
                        y_off_r      <= 12'd0;
                        y_end_r      <= 12'd800;
                        sub_x_max_r  <= 5'd17;
                        sub_y_max_r  <= 5'd31;
                        row_stride_r <= 12'd80;
                        oia_row_r    <= 5'd24;
                        is_1x_y_r    <= 1'b0;
                        is_oia_gap_r <= 1'b0;
                        cell_style_r <= 2'd0;
                    end
                endcase
            end

            assign h_act      = h_act_r;
            assign h_sync_s   = h_sync_s_r;
            assign h_sync_e   = h_sync_e_r;
            assign v_act      = v_act_r;
            assign v_sync_s   = v_sync_s_r;
            assign v_sync_e   = v_sync_e_r;
            assign h_pol_neg  = h_pol_neg_r;
            assign v_pol_neg  = v_pol_neg_r;
            assign x_off      = x_off_r;
            assign x_end      = x_end_r;
            assign y_off      = y_off_r;
            assign y_end      = y_end_r;
            assign sub_x_max  = sub_x_max_r;
            assign sub_y_max  = sub_y_max_r;
            assign row_stride = row_stride_r;
            assign oia_row    = oia_row_r;
            assign is_1x_y    = is_1x_y_r;
            assign is_oia_gap = is_oia_gap_r;
            assign cell_style = cell_style_r;
        end else begin : gen_fixed_geom
            wire _unused_vmode = |video_mode;
            assign h_act      = VGA_640X480 ? 12'd640 : (mode_timing ? 12'd1680 : 12'd1280);
            assign h_sync_s   = VGA_640X480  ? 12'd656
                              : mode_timing  ? 12'd1784
                              : VGA_1280X960 ? 12'd1376 : 12'd1328;
            assign h_sync_e   = VGA_640X480  ? 12'd752
                              : mode_timing  ? 12'd1960
                              : VGA_1280X960 ? 12'd1488 : 12'd1440;
            assign v_act      = VGA_640X480  ? 12'd480
                              : mode_timing  ? 12'd1050
                              : VGA_1280X960 ? 12'd960  : 12'd1024;
            assign v_sync_s   = VGA_640X480  ? 12'd490
                              : mode_timing  ? 12'd1053
                              : VGA_1280X960 ? 12'd961  : 12'd1025;
            assign v_sync_e   = VGA_640X480  ? 12'd492
                              : mode_timing  ? 12'd1059
                              : VGA_1280X960 ? 12'd964  : 12'd1028;
            assign h_pol_neg  = (VGA_640X480 || mode_timing);
            assign v_pol_neg  = (VGA_640X480 != 0);
            assign x_off      = VGA_640X480 ? 12'd0
                              : (mode_132 ? (mode_timing ? 12'd246 : 12'd46)
                                          : (mode_timing ? 12'd200 : 12'd0));
            assign x_end      = x_off + (VGA_640X480 ? 12'd640 : (mode_132 ? 12'd1188 : 12'd1280));
            assign y_off      = VGA_640X480  ? 12'd40
                              : (mode_132 ? (mode_timing ? 12'd77 : (VGA_1280X960 ? 12'd30 : 12'd64))
                                          : (mode_timing ? 12'd125 : (VGA_1280X960 ? 12'd78 : 12'd112)));
            assign y_end      = y_off + (VGA_640X480  ? 12'd400
                                       : VGA_1280X960 ? (mode_132 ? 12'd900 : 12'd804)
                                                      : (mode_132 ? 12'd896 : 12'd800));
            assign sub_x_max  = VGA_640X480 ? 5'd7 : (mode_132 ? 5'd8 : 5'd15);
            assign sub_y_max  = VGA_640X480 ? 5'd15 : 5'd31;
            assign row_stride = VGA_640X480 ? 12'd80 : (mode_132 ? 12'd132 : 12'd80);
            assign oia_row    = VGA_640X480 ? 5'd24  : (mode_132 ? 5'd27 : 5'd24);
            assign is_1x_y    = (VGA_640X480 != 0);
            assign is_oia_gap = (VGA_1280X960 && !VGA_640X480 && !mode_timing);
            assign cell_style = VGA_640X480 ? 2'd3 : (mode_132 ? 2'd1 : 2'd2);
        end
    endgenerate

    /* verilator lint_off UNSIGNED */
    wire h_in_grid = (h_cnt >= x_off) && (h_cnt < x_end);
    /* verilator lint_on UNSIGNED */
    wire v_in_grid = (v_cnt >= y_off) && (v_cnt < y_end);
    wire s0_in_grid = h_in_grid && v_in_grid;

    reg [4:0]  sub_x;
    reg [7:0]  col;
    reg [4:0]  sub_y;
    reg [4:0]  row;
    reg [11:0] row_base;
    reg        in_oia_gap;
    reg [1:0]  oia_gap_cnt;

    wire s0_in_gap   = is_oia_gap ? in_oia_gap : 1'b0;
    wire s0_gap_rule = s0_in_grid && s0_in_gap && (oia_gap_cnt >= 2'd2);

    wire hsync_s0 = h_pol_neg ? ~((h_cnt >= h_sync_s) && (h_cnt < h_sync_e))
                              :  ((h_cnt >= h_sync_s) && (h_cnt < h_sync_e));
    wire vsync_s0 = v_pol_neg ? ~((v_cnt >= v_sync_s) && (v_cnt < v_sync_e))
                              :  ((v_cnt >= v_sync_s) && (v_cnt < v_sync_e));
    wire de_s0    = (h_cnt < h_act) && (v_cnt < v_act);

    // Silence unused timing raw sync/de warnings cleanly (we align directly to h_cnt/v_cnt)
    wire _unused_timing = hsync_raw | vsync_raw | de_raw;

    always @(posedge pix_clk) begin
        if (rst) begin
            sub_x       <= 5'd0;
            col         <= 8'd0;
            sub_y       <= 5'd0;
            row         <= 5'd0;
            row_base    <= 12'd0;
            in_oia_gap  <= 1'b0;
            oia_gap_cnt <= 2'd0;
        end else begin
            // Horizontal character counters
            if (!h_in_grid) begin
                sub_x <= 5'd0;
                col   <= 8'd0;
            end else if (sub_x == sub_x_max) begin
                sub_x <= 5'd0;
                col   <= col + 8'd1;
            end else begin
                sub_x <= sub_x + 5'd1;
            end

            // Vertical character counters advance once per line at h_cnt == h_act
            if (!v_in_grid) begin
                sub_y       <= 5'd0;
                row         <= 5'd0;
                row_base    <= 12'd0;
                in_oia_gap  <= 1'b0;
                oia_gap_cnt <= 2'd0;
            end else if (h_cnt == h_act) begin
                if (in_oia_gap) begin
                    if (oia_gap_cnt == 2'd3) begin
                        in_oia_gap  <= 1'b0;
                        oia_gap_cnt <= 2'd0;
                        row         <= row + 5'd1;
                        row_base    <= row_base + row_stride;
                    end else begin
                        oia_gap_cnt <= oia_gap_cnt + 2'd1;
                    end
                end else if (sub_y == sub_y_max) begin
                    sub_y <= 5'd0;
                    if (is_oia_gap && (row == (oia_row - 5'd1))) begin
                        in_oia_gap  <= 1'b1;
                        oia_gap_cnt <= 2'd0;
                    end else begin
                        row      <= row + 5'd1;
                        row_base <= row_base + row_stride;
                    end
                end else begin
                    sub_y <= sub_y + 5'd1;
                end
            end
        end
    end

    // ------------------------------------------------------------------
    // 3. Stage 1: Simple dual-port Cell RAM ((1<<CELL_AW) x 16-bit -> BRAM)
    // ------------------------------------------------------------------
    reg [15:0] cell_ram [0:(1<<CELL_AW)-1];
    reg [15:0] cell_rd_data;

    wire [11:0] s0_cell_addr = row_base + {4'd0, col};
    wire _unused_addr_hi = |wr_addr | |s0_cell_addr;

    always @(posedge wr_clk) begin
        if (wr_en) begin
            cell_ram[wr_addr[CELL_AW-1:0]] <= wr_data;
        end
    end

    reg [4:0] s1_sub_x;
    reg [4:0] s1_sub_y;
    reg [4:0] s1_row;
    reg [7:0] s1_col;
    reg       s1_in_grid;
    reg       s1_in_gap;
    reg       s1_gap_rule;
    reg       s1_hsync;
    reg       s1_vsync;
    reg       s1_de;

    always @(posedge pix_clk) begin
        cell_rd_data <= cell_ram[s0_cell_addr[CELL_AW-1:0]];
        if (rst) begin
            s1_sub_x    <= 5'd0;
            s1_sub_y    <= 5'd0;
            s1_row      <= 5'd0;
            s1_col      <= 8'd0;
            s1_in_grid  <= 1'b0;
            s1_in_gap   <= 1'b0;
            s1_gap_rule <= 1'b0;
            s1_hsync    <= 1'b0;
            s1_vsync    <= 1'b0;
            s1_de       <= 1'b0;
        end else begin
            s1_sub_x    <= sub_x;
            s1_sub_y    <= sub_y;
            s1_row      <= row;
            s1_col      <= col;
            s1_in_grid  <= s0_in_grid;
            s1_in_gap   <= s0_in_gap;
            s1_gap_rule <= s0_gap_rule;
            s1_hsync    <= hsync_s0;
            s1_vsync    <= vsync_s0;
            s1_de       <= de_s0;
        end
    end

    // ------------------------------------------------------------------
    // 4. Stage 2: Font ROM lookup (4096 x 8-bit -> BRAM)
    // ------------------------------------------------------------------
    wire [7:0] s2_glyph_bits;
    wire [3:0] s1_glyph_row = is_1x_y ? s1_sub_y[3:0] : s1_sub_y[4:1];

    pano5250_font_rom #(
        .FONT_HEX (FONT_HEX)
    ) u_font_rom (
        .clk        (pix_clk),
        .glyph_idx  (cell_rd_data[7:0]),
        .glyph_row  (s1_glyph_row),
        .glyph_bits (s2_glyph_bits)
    );

    wire       s1_box_glyph = (cell_rd_data[7:4] == 4'h8)
                            || ((cell_rd_data[7:3] == 5'b10010) && (cell_rd_data[2:0] <= 3'd5));
    wire [2:0] s1_sub_x_14  = s1_sub_x[3:1] + {2'b00, s1_sub_x[0]};

    reg [2:0] s1_font_bit;
    reg       s1_glyph_blk;
    always @(*) begin
        case (cell_style)
            2'd0: begin // 18x32 (1440x800): 2x bits 7..0 on cols 0..15, repeat bit 0 on 16..17 for box/block
                s1_font_bit  = s1_sub_x[4] ? 3'd0 : (3'd7 - s1_sub_x[3:1]);
                s1_glyph_blk = s1_sub_x[4] && !s1_box_glyph;
            end
            2'd1: begin // 9x16 (720x400) / 9x32 (1280x960 132-col): 1x bits 7..0, repeat bit 0 on col 8 for box/block
                s1_font_bit  = s1_sub_x[3] ? 3'd0 : (3'd7 - s1_sub_x[2:0]);
                s1_glyph_blk = s1_sub_x[3] && !s1_box_glyph;
            end
            2'd2: begin // 16x32 legacy (1280x960 / 1280x1024 / 1680x1050 80-col)
                s1_font_bit  = s1_box_glyph ? (3'd7 - s1_sub_x[3:1]) : (3'd7 - s1_sub_x_14);
                s1_glyph_blk = !s1_box_glyph && (s1_sub_x >= 5'd14);
            end
            default: begin // 8x16 (640x480)
                s1_font_bit  = 3'd7 - s1_sub_x[2:0];
                s1_glyph_blk = 1'b0;
            end
        endcase
    end

    wire       s1_ul_row    = (s1_glyph_row == 4'd14);
    wire       s1_cs_pos    = (s1_sub_x == 5'd0) && (s1_glyph_row == 4'd14);
    wire       s1_cur_cell  = cursor_en && !s1_in_gap
                            && (s1_row == cursor_row)
                            && (s1_col == cursor_col)
                            && (cursor_block ? 1'b1 : (s1_glyph_row >= 4'd13));
    wire       s1_mouse_bdr = mouse_en && !s1_in_gap
                            && (s1_row == mouse_row)
                            && (s1_col == mouse_col)
                            && ((s1_sub_y < 5'd2) || (s1_sub_y >= (sub_y_max - 5'd1))
                             || (s1_sub_x < 5'd2) || (s1_sub_x >= (sub_x_max - 5'd1)));
    wire [4:0] s1_rule_h    = is_1x_y ? 5'd1 : 5'd2;
    wire       s1_oia_line  = oia_rule_en && (is_oia_gap
                                              ? s1_gap_rule
                                              : ((s1_row == oia_row) && (s1_sub_y < s1_rule_h)));
    wire       s1_split_ln  = split_en && !s1_in_gap && (s1_row == split_row) && (s1_sub_y < s1_rule_h);

    reg [7:0] s2_attr;
    reg [2:0] s2_font_bit_sel;
    reg       s2_glyph_blank;
    reg       s2_ul_row;
    reg       s2_cs_pos;
    reg       s2_cur_cell;
    reg       s2_mouse_border;
    reg       s2_rule_on;
    reg       s2_in_grid;
    reg       s2_in_gap;
    reg       s2_sub_y0;
    reg       s2_hsync;
    reg       s2_vsync;
    reg       s2_de;

    always @(posedge pix_clk) begin
        if (rst) begin
            s2_attr         <= 8'd0;
            s2_font_bit_sel <= 3'd0;
            s2_glyph_blank  <= 1'b0;
            s2_ul_row       <= 1'b0;
            s2_cs_pos       <= 1'b0;
            s2_cur_cell     <= 1'b0;
            s2_mouse_border <= 1'b0;
            s2_rule_on      <= 1'b0;
            s2_in_grid      <= 1'b0;
            s2_in_gap       <= 1'b0;
            s2_sub_y0       <= 1'b0;
            s2_hsync        <= 1'b0;
            s2_vsync        <= 1'b0;
            s2_de           <= 1'b0;
        end else begin
            s2_attr         <= cell_rd_data[15:8];
            s2_font_bit_sel <= s1_font_bit;
            s2_glyph_blank  <= s1_glyph_blk;
            s2_ul_row       <= s1_ul_row;
            s2_cs_pos       <= s1_cs_pos;
            s2_cur_cell     <= s1_cur_cell;
            s2_mouse_border <= s1_mouse_bdr;
            s2_rule_on      <= s1_oia_line || s1_split_ln;
            s2_in_grid      <= s1_in_grid;
            s2_in_gap       <= s1_in_gap;
            s2_sub_y0       <= s1_sub_y[0];
            s2_hsync        <= s1_hsync;
            s2_vsync        <= s1_vsync;
            s2_de           <= s1_de;
        end
    end

    // ------------------------------------------------------------------
    // 5. Stage 3: Attribute evaluation, cursor, OIA/split, palette, scanline
    // ------------------------------------------------------------------
    wire [2:0] attr_color = s2_attr[2:0];
    wire       attr_ri    = s2_attr[3];
    wire       attr_ul    = s2_attr[4];
    wire       attr_bl    = s2_attr[5];
    wire       attr_cs    = s2_attr[6];
    wire       attr_nd    = s2_attr[7];

    wire       glyph_px = s2_glyph_blank ? 1'b0 : s2_glyph_bits[s2_font_bit_sel];

    wire       ul_px = attr_ul && s2_ul_row;
    wire       cs_px = attr_cs && s2_cs_pos;

    wire       fg_raw = attr_nd ? 1'b0 : ((attr_bl && blink_phase) ? 1'b0 : (glyph_px | ul_px | cs_px));
    wire       fg_ri  = attr_ri ? ~fg_raw : fg_raw;

    wire       cur_px  = s2_cur_cell && (!cursor_blink || !blink_phase);
    wire       px_text = s2_in_gap ? 1'b0 : (cur_px ? ~fg_ri : fg_ri);

    wire       px_on   = s2_mouse_border ? ~px_text : px_text;

    // Palette lookup
    reg [23:0] pal_fg;
    reg [23:0] pal_rule;

    always @(*) begin
        case (palette_sel)
            2'd0: begin
                // IBM 3179 / 3488 7-Color palette
                pal_rule = 24'h48_90_FF;
                case (attr_color)
                    3'd0: pal_fg = 24'h20_E8_40; // Green
                    3'd1: pal_fg = 24'hF0_F4_F0; // White
                    3'd2: pal_fg = 24'hFF_38_38; // Red
                    3'd3: pal_fg = 24'h28_F0_F0; // Turquoise
                    3'd4: pal_fg = 24'hFF_E8_30; // Yellow
                    3'd5: pal_fg = 24'hFF_58_C8; // Pink
                    3'd6: pal_fg = 24'h48_90_FF; // Blue
                    default: pal_fg = 24'h00_00_00; // Black
                endcase
            end
            2'd1: begin
                // IBM 5251 Green phosphor (P39)
                pal_rule = 24'h24_F0_50;
                case (attr_color)
                    3'd1: pal_fg = 24'hA0_FF_A8;
                    3'd2: pal_fg = 24'h32_FF_60;
                    3'd4: pal_fg = 24'h74_FF_88;
                    3'd5: pal_fg = 24'h32_FF_60;
                    3'd6: pal_fg = 24'h18_C8_40;
                    3'd7: pal_fg = 24'h00_00_00;
                    default: pal_fg = 24'h24_F0_50;
                endcase
            end
            2'd2: begin
                // Amber phosphor
                pal_rule = 24'hFF_B0_20;
                case (attr_color)
                    3'd1: pal_fg = 24'hFF_D8_78;
                    3'd2: pal_fg = 24'hFF_C4_40;
                    3'd4: pal_fg = 24'hFF_CC_58;
                    3'd5: pal_fg = 24'hFF_B8_38;
                    3'd6: pal_fg = 24'hD8_8C_14;
                    3'd7: pal_fg = 24'h00_00_00;
                    default: pal_fg = 24'hFF_B0_20;
                endcase
            end
            default: begin
                // High-contrast monochrome white
                pal_rule = 24'hE8_EC_E8;
                case (attr_color)
                    3'd1, 3'd2, 3'd4: pal_fg = 24'hFF_FF_FF;
                    3'd3: pal_fg = 24'hD8_E0_D8;
                    3'd5: pal_fg = 24'hE0_E0_E0;
                    3'd6: pal_fg = 24'hB8_C0_B8;
                    3'd7: pal_fg = 24'h00_00_00;
                    default: pal_fg = 24'hE8_EC_E8;
                endcase
            end
        endcase
    end

    wire dim_scanline = is_1x_y ? 1'b0 : (scanline_en && s2_sub_y0);

    // Stage 3a: Register pixel decision and palette lookup to close >108 MHz timing
    reg        s3_px_on;
    reg        s3_rule_on;
    reg [23:0] s3_pal_fg;
    reg [23:0] s3_pal_rule;
    reg        s3_dim;
    reg        s3_active;
    reg        s3_hsync;
    reg        s3_vsync;
    reg        s3_de;

    always @(posedge pix_clk) begin
        if (rst) begin
            s3_px_on    <= 1'b0;
            s3_rule_on  <= 1'b0;
            s3_pal_fg   <= 24'd0;
            s3_pal_rule <= 24'd0;
            s3_dim      <= 1'b0;
            s3_active   <= 1'b0;
            s3_hsync    <= 1'b0;
            s3_vsync    <= 1'b0;
            s3_de       <= 1'b0;
        end else begin
            s3_px_on    <= px_on;
            s3_rule_on  <= s2_rule_on;
            s3_pal_fg   <= pal_fg;
            s3_pal_rule <= pal_rule;
            s3_dim      <= dim_scanline;
            s3_active   <= s2_de && s2_in_grid;
            s3_hsync    <= s2_hsync;
            s3_vsync    <= s2_vsync;
            s3_de       <= s2_de;
        end
    end

    // Stage 3b: Final RGB mux and scanline dimming (no rst -> avoids left-edge IOB SR pins)
    wire [23:0] px_color = s3_rule_on ? s3_pal_rule
                         : (s3_px_on ? s3_pal_fg : 24'h00_00_00);
    wire [7:0] out_r = s3_dim ? {1'b0, px_color[23:17]} : px_color[23:16];
    wire [7:0] out_g = s3_dim ? {1'b0, px_color[15:9]}  : px_color[15:8];
    wire [7:0] out_b = s3_dim ? {1'b0, px_color[7:1]}   : px_color[7:0];

    initial begin
        rgb_r     = 8'd0;
        rgb_g     = 8'd0;
        rgb_b     = 8'd0;
        hsync_out = 1'b0;
        vsync_out = 1'b0;
        de_out    = 1'b0;
    end

    always @(posedge pix_clk) begin
        if (s3_active) begin
            rgb_r <= out_r;
            rgb_g <= out_g;
            rgb_b <= out_b;
        end else begin
            rgb_r <= 8'd0;
            rgb_g <= 8'd0;
            rgb_b <= 8'd0;
        end
        hsync_out <= s3_hsync;
        vsync_out <= s3_vsync;
        de_out    <= s3_de;
    end

endmodule
