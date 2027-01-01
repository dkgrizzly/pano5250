// SPDX-License-Identifier: MIT
// Pano5250 — VESA display timing generator
// Fixed mode: 640x480 / 1280x960 / 1280x1024 / 1680x1050 (ENABLE_MULTI_VMODE=0)
// Multi mode: 0=1440x800@60, 1=720x400@70, 2=1280x960@60, 3=640x480@60 (ENABLE_MULTI_VMODE=1)

module pano5250_timing #(
    parameter VGA_640X480        = 0,
    parameter VGA_1280X960       = 0,
    parameter ENABLE_MULTI_VMODE = 0
) (
    input  wire        clk,
    input  wire        rst,
    input  wire        mode_timing, // 0: 1280x1024@60Hz (or 640x480), 1: 1680x1050@60Hz
    input  wire [1:0]  video_mode,  // ENABLE_MULTI_VMODE: 0=1440x800, 1=720x400, 2=1280x960, 3=640x480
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

    // 1440x800@59.91Hz CVT (94.000 MHz pixel clock, -H / +V)
    localparam [11:0] H1440_ACT   = 12'd1440;
    localparam [11:0] H1440_FP    = 12'd80;
    localparam [11:0] H1440_SYNC  = 12'd144;
    localparam [11:0] H1440_TOTAL = 12'd1888;
    localparam [11:0] V800_ACT    = 12'd800;
    localparam [11:0] V800_FP     = 12'd3;
    localparam [11:0] V800_SYNC   = 12'd10;
    localparam [11:0] V800_TOTAL  = 12'd831;

    // 720x400@70.08Hz IBM VGA (28.320 MHz pixel clock, -H / +V)
    localparam [11:0] H720_ACT    = 12'd720;
    localparam [11:0] H720_FP     = 12'd18;
    localparam [11:0] H720_SYNC   = 12'd108;
    localparam [11:0] H720_TOTAL  = 12'd900;
    localparam [11:0] V400_ACT    = 12'd400;
    localparam [11:0] V400_FP     = 12'd12;
    localparam [11:0] V400_SYNC   = 12'd2;
    localparam [11:0] V400_TOTAL  = 12'd449;

    // 1280x960@60Hz (108.00 MHz pixel clock, +H / +V)
    localparam [11:0] H960_ACT    = 12'd1280;
    localparam [11:0] H960_FP     = 12'd96;
    localparam [11:0] H960_SYNC   = 12'd112;
    localparam [11:0] H960_TOTAL  = 12'd1800;
    localparam [11:0] V960_ACT    = 12'd960;
    localparam [11:0] V960_FP     = 12'd1;
    localparam [11:0] V960_SYNC   = 12'd3;
    localparam [11:0] V960_TOTAL  = 12'd1000;

    // 640x480@60Hz (25.200 MHz pixel clock, -H / -V)
    localparam [11:0] H640_ACT    = 12'd640;
    localparam [11:0] H640_FP     = 12'd16;
    localparam [11:0] H640_SYNC   = 12'd96;
    localparam [11:0] H640_TOTAL  = 12'd800;
    localparam [11:0] V480_ACT    = 12'd480;
    localparam [11:0] V480_FP     = 12'd10;
    localparam [11:0] V480_SYNC   = 12'd2;
    localparam [11:0] V480_TOTAL  = 12'd525;

    wire _unused_mode = mode_timing | |video_mode;

    generate
        if (ENABLE_MULTI_VMODE == 1) begin : gen_multi_timing
            (* ASYNC_REG = "TRUE" *) reg [1:0] vm_s0 = 2'd0;
            (* ASYNC_REG = "TRUE" *) reg [1:0] vm_s1 = 2'd0;
            reg [1:0]  vm_active    = 2'd0;
            reg [11:0] h_act_r      = H1440_ACT;
            reg [11:0] h_sync_s_r   = H1440_ACT + H1440_FP;
            reg [11:0] h_sync_e_r   = H1440_ACT + H1440_FP + H1440_SYNC;
            reg [11:0] h_total_m1_r = H1440_TOTAL - 12'd1;
            reg [11:0] v_act_r      = V800_ACT;
            reg [11:0] v_act_m1_r   = V800_ACT - 12'd1;
            reg [11:0] v_sync_s_r   = V800_ACT + V800_FP;
            reg [11:0] v_sync_e_r   = V800_ACT + V800_FP + V800_SYNC;
            reg [11:0] v_total_m1_r = V800_TOTAL - 12'd1;
            reg        h_pol_neg_r  = 1'b1;
            reg        v_pol_neg_r  = 1'b0;

            wire h_sync_act = (h_cnt >= h_sync_s_r) && (h_cnt < h_sync_e_r);
            wire v_sync_act = (v_cnt >= v_sync_s_r) && (v_cnt < v_sync_e_r);

            always @(posedge clk) begin
                vm_s0 <= video_mode;
                vm_s1 <= vm_s0;

                if (rst) begin
                    h_cnt      <= 12'd0;
                    v_cnt      <= 12'd0;
                    hsync      <= 1'b0;
                    vsync      <= 1'b0;
                    de         <= 1'b0;
                    frame_tick <= 1'b0;
                    vm_active  <= vm_s1;
                    case (vm_s1)
                        2'd1: begin
                            h_act_r      <= H720_ACT;
                            h_sync_s_r   <= H720_ACT + H720_FP;
                            h_sync_e_r   <= H720_ACT + H720_FP + H720_SYNC;
                            h_total_m1_r <= H720_TOTAL - 12'd1;
                            v_act_r      <= V400_ACT;
                            v_act_m1_r   <= V400_ACT - 12'd1;
                            v_sync_s_r   <= V400_ACT + V400_FP;
                            v_sync_e_r   <= V400_ACT + V400_FP + V400_SYNC;
                            v_total_m1_r <= V400_TOTAL - 12'd1;
                            h_pol_neg_r  <= 1'b1;
                            v_pol_neg_r  <= 1'b0;
                        end
                        2'd2: begin
                            h_act_r      <= H960_ACT;
                            h_sync_s_r   <= H960_ACT + H960_FP;
                            h_sync_e_r   <= H960_ACT + H960_FP + H960_SYNC;
                            h_total_m1_r <= H960_TOTAL - 12'd1;
                            v_act_r      <= V960_ACT;
                            v_act_m1_r   <= V960_ACT - 12'd1;
                            v_sync_s_r   <= V960_ACT + V960_FP;
                            v_sync_e_r   <= V960_ACT + V960_FP + V960_SYNC;
                            v_total_m1_r <= V960_TOTAL - 12'd1;
                            h_pol_neg_r  <= 1'b0;
                            v_pol_neg_r  <= 1'b0;
                        end
                        2'd3: begin
                            h_act_r      <= H640_ACT;
                            h_sync_s_r   <= H640_ACT + H640_FP;
                            h_sync_e_r   <= H640_ACT + H640_FP + H640_SYNC;
                            h_total_m1_r <= H640_TOTAL - 12'd1;
                            v_act_r      <= V480_ACT;
                            v_act_m1_r   <= V480_ACT - 12'd1;
                            v_sync_s_r   <= V480_ACT + V480_FP;
                            v_sync_e_r   <= V480_ACT + V480_FP + V480_SYNC;
                            v_total_m1_r <= V480_TOTAL - 12'd1;
                            h_pol_neg_r  <= 1'b1;
                            v_pol_neg_r  <= 1'b1;
                        end
                        default: begin
                            h_act_r      <= H1440_ACT;
                            h_sync_s_r   <= H1440_ACT + H1440_FP;
                            h_sync_e_r   <= H1440_ACT + H1440_FP + H1440_SYNC;
                            h_total_m1_r <= H1440_TOTAL - 12'd1;
                            v_act_r      <= V800_ACT;
                            v_act_m1_r   <= V800_ACT - 12'd1;
                            v_sync_s_r   <= V800_ACT + V800_FP;
                            v_sync_e_r   <= V800_ACT + V800_FP + V800_SYNC;
                            v_total_m1_r <= V800_TOTAL - 12'd1;
                            h_pol_neg_r  <= 1'b1;
                            v_pol_neg_r  <= 1'b0;
                        end
                    endcase
                end else if (vm_s1 != vm_active) begin
                    h_cnt      <= 12'd0;
                    v_cnt      <= 12'd0;
                    hsync      <= 1'b0;
                    vsync      <= 1'b0;
                    de         <= 1'b0;
                    frame_tick <= 1'b0;
                    vm_active  <= vm_s1;
                    case (vm_s1)
                        2'd1: begin
                            h_act_r      <= H720_ACT;
                            h_sync_s_r   <= H720_ACT + H720_FP;
                            h_sync_e_r   <= H720_ACT + H720_FP + H720_SYNC;
                            h_total_m1_r <= H720_TOTAL - 12'd1;
                            v_act_r      <= V400_ACT;
                            v_act_m1_r   <= V400_ACT - 12'd1;
                            v_sync_s_r   <= V400_ACT + V400_FP;
                            v_sync_e_r   <= V400_ACT + V400_FP + V400_SYNC;
                            v_total_m1_r <= V400_TOTAL - 12'd1;
                            h_pol_neg_r  <= 1'b1;
                            v_pol_neg_r  <= 1'b0;
                        end
                        2'd2: begin
                            h_act_r      <= H960_ACT;
                            h_sync_s_r   <= H960_ACT + H960_FP;
                            h_sync_e_r   <= H960_ACT + H960_FP + H960_SYNC;
                            h_total_m1_r <= H960_TOTAL - 12'd1;
                            v_act_r      <= V960_ACT;
                            v_act_m1_r   <= V960_ACT - 12'd1;
                            v_sync_s_r   <= V960_ACT + V960_FP;
                            v_sync_e_r   <= V960_ACT + V960_FP + V960_SYNC;
                            v_total_m1_r <= V960_TOTAL - 12'd1;
                            h_pol_neg_r  <= 1'b0;
                            v_pol_neg_r  <= 1'b0;
                        end
                        2'd3: begin
                            h_act_r      <= H640_ACT;
                            h_sync_s_r   <= H640_ACT + H640_FP;
                            h_sync_e_r   <= H640_ACT + H640_FP + H640_SYNC;
                            h_total_m1_r <= H640_TOTAL - 12'd1;
                            v_act_r      <= V480_ACT;
                            v_act_m1_r   <= V480_ACT - 12'd1;
                            v_sync_s_r   <= V480_ACT + V480_FP;
                            v_sync_e_r   <= V480_ACT + V480_FP + V480_SYNC;
                            v_total_m1_r <= V480_TOTAL - 12'd1;
                            h_pol_neg_r  <= 1'b1;
                            v_pol_neg_r  <= 1'b1;
                        end
                        default: begin
                            h_act_r      <= H1440_ACT;
                            h_sync_s_r   <= H1440_ACT + H1440_FP;
                            h_sync_e_r   <= H1440_ACT + H1440_FP + H1440_SYNC;
                            h_total_m1_r <= H1440_TOTAL - 12'd1;
                            v_act_r      <= V800_ACT;
                            v_act_m1_r   <= V800_ACT - 12'd1;
                            v_sync_s_r   <= V800_ACT + V800_FP;
                            v_sync_e_r   <= V800_ACT + V800_FP + V800_SYNC;
                            v_total_m1_r <= V800_TOTAL - 12'd1;
                            h_pol_neg_r  <= 1'b1;
                            v_pol_neg_r  <= 1'b0;
                        end
                    endcase
                end else begin
                    frame_tick <= 1'b0;
                    if (h_cnt == h_total_m1_r) begin
                        h_cnt <= 12'd0;
                        if (v_cnt == v_total_m1_r) begin
                            v_cnt <= 12'd0;
                        end else begin
                            v_cnt <= v_cnt + 12'd1;
                            if (v_cnt == v_act_m1_r)
                                frame_tick <= 1'b1;
                        end
                    end else begin
                        h_cnt <= h_cnt + 12'd1;
                    end

                    hsync <= h_pol_neg_r ? ~h_sync_act : h_sync_act;
                    vsync <= v_pol_neg_r ? ~v_sync_act : v_sync_act;
                    de    <= (h_cnt < h_act_r) && (v_cnt < v_act_r);
                end
            end
        end else begin : gen_fixed_timing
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

                    hsync <= (VGA_640X480 || mode_timing) ? ~h_sync_active : h_sync_active;
                    vsync <= VGA_640X480 ? ~v_sync_active : v_sync_active;
                    de    <= (h_cnt < h_act) && (v_cnt < v_act);
                end
            end
        end
    endgenerate

endmodule
