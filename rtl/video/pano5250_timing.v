// SPDX-License-Identifier: MIT
// Pano5250 — VESA display timing generator (640x480 / 1280x960 / 1280x1024 / 1680x1050)

module pano5250_timing #(
    parameter VGA_640X480  = 0,
    parameter VGA_1280X960 = 0
) (
    input  wire        clk,
    input  wire        rst,
    input  wire        mode_timing, // 0: 1280x1024@60Hz (or 640x480), 1: 1680x1050@60Hz
    output reg  [11:0] h_cnt,
    output reg  [11:0] v_cnt,
    output reg         hsync,
    output reg         vsync,
    output reg         de,
    output reg         frame_tick
);

    // 1280x1024@60Hz (108.00 MHz pixel clock, +H / +V)
    localparam [11:0] H1280_ACT   = 12'd1280;
    localparam [11:0] H1280_FP    = 12'd48;
    localparam [11:0] H1280_SYNC  = 12'd112;
    localparam [11:0] H1280_TOTAL = 12'd1688;
    localparam [11:0] V1024_ACT   = 12'd1024;
    localparam [11:0] V1024_FP    = 12'd1;
    localparam [11:0] V1024_SYNC  = 12'd3;
    localparam [11:0] V1024_TOTAL = 12'd1066;

    // 1680x1050@60Hz (146.25 MHz pixel clock, -H / +V)
    localparam [11:0] H1680_ACT   = 12'd1680;
    localparam [11:0] H1680_FP    = 12'd104;
    localparam [11:0] H1680_SYNC  = 12'd176;
    localparam [11:0] H1680_TOTAL = 12'd2240;
    localparam [11:0] V1050_ACT   = 12'd1050;
    localparam [11:0] V1050_FP    = 12'd3;
    localparam [11:0] V1050_SYNC  = 12'd6;
    localparam [11:0] V1050_TOTAL = 12'd1089;

    // 1280x960@60Hz (108.00 MHz pixel clock, +H / +V)
    localparam [11:0] H960_ACT   = 12'd1280;
    localparam [11:0] H960_FP    = 12'd96;
    localparam [11:0] H960_SYNC  = 12'd112;
    localparam [11:0] H960_TOTAL = 12'd1800;
    localparam [11:0] V960_ACT   = 12'd960;
    localparam [11:0] V960_FP    = 12'd1;
    localparam [11:0] V960_SYNC  = 12'd3;
    localparam [11:0] V960_TOTAL = 12'd1000;

    // 640x480@60Hz (25.00 MHz pixel clock, -H / -V)
    localparam [11:0] H640_ACT   = 12'd640;
    localparam [11:0] H640_FP    = 12'd16;
    localparam [11:0] H640_SYNC  = 12'd96;
    localparam [11:0] H640_TOTAL = 12'd800;
    localparam [11:0] V480_ACT   = 12'd480;
    localparam [11:0] V480_FP    = 12'd10;
    localparam [11:0] V480_SYNC  = 12'd2;
    localparam [11:0] V480_TOTAL = 12'd525;

    wire _unused_mode = mode_timing;

    wire [11:0] h_act    = VGA_640X480  ? H640_ACT
                         : mode_timing  ? H1680_ACT
                         : VGA_1280X960 ? H960_ACT : H1280_ACT;
    wire [11:0] h_sync_s = VGA_640X480  ? (H640_ACT + H640_FP)
                         : mode_timing  ? (H1680_ACT + H1680_FP)
                         : VGA_1280X960 ? (H960_ACT + H960_FP)
                                        : (H1280_ACT + H1280_FP);
    wire [11:0] h_sync_e = VGA_640X480  ? (H640_ACT + H640_FP + H640_SYNC)
                         : mode_timing  ? (H1680_ACT + H1680_FP + H1680_SYNC)
                         : VGA_1280X960 ? (H960_ACT + H960_FP + H960_SYNC)
                                        : (H1280_ACT + H1280_FP + H1280_SYNC);
    wire [11:0] h_total  = VGA_640X480  ? H640_TOTAL
                         : mode_timing  ? H1680_TOTAL
                         : VGA_1280X960 ? H960_TOTAL : H1280_TOTAL;

    wire [11:0] v_act    = VGA_640X480  ? V480_ACT
                         : mode_timing  ? V1050_ACT
                         : VGA_1280X960 ? V960_ACT : V1024_ACT;
    wire [11:0] v_sync_s = VGA_640X480  ? (V480_ACT + V480_FP)
                         : mode_timing  ? (V1050_ACT + V1050_FP)
                         : VGA_1280X960 ? (V960_ACT + V960_FP)
                                        : (V1024_ACT + V1024_FP);
    wire [11:0] v_sync_e = VGA_640X480  ? (V480_ACT + V480_FP + V480_SYNC)
                         : mode_timing  ? (V1050_ACT + V1050_FP + V1050_SYNC)
                         : VGA_1280X960 ? (V960_ACT + V960_FP + V960_SYNC)
                                        : (V1024_ACT + V1024_FP + V1024_SYNC);
    wire [11:0] v_total  = VGA_640X480  ? V480_TOTAL
                         : mode_timing  ? V1050_TOTAL
                         : VGA_1280X960 ? V960_TOTAL : V1024_TOTAL;

    wire h_sync_active = (h_cnt >= h_sync_s) && (h_cnt < h_sync_e);
    wire v_sync_active = (v_cnt >= v_sync_s) && (v_cnt < v_sync_e);

    always @(posedge clk) begin
        if (rst) begin
            h_cnt      <= 12'd0;
            v_cnt      <= 12'd0;
            hsync      <= 1'b0;
            vsync      <= 1'b0;
            de         <= 1'b0;
            frame_tick <= 1'b0;
        end else begin
            frame_tick <= 1'b0;

            if (h_cnt == h_total - 12'd1) begin
                h_cnt <= 12'd0;
                if (v_cnt == v_total - 12'd1) begin
                    v_cnt <= 12'd0;
                end else begin
                    v_cnt <= v_cnt + 12'd1;
                    if (v_cnt == v_act - 12'd1)
                        frame_tick <= 1'b1;
                end
            end else begin
                h_cnt <= h_cnt + 12'd1;
            end

            // Registered sync and data-enable aligned to current counters
            hsync <= (VGA_640X480 || mode_timing) ? ~h_sync_active : h_sync_active;
            vsync <= VGA_640X480 ? ~v_sync_active : v_sync_active;
            de    <= (h_cnt < h_act) && (v_cnt < v_act);
        end
    end

endmodule
