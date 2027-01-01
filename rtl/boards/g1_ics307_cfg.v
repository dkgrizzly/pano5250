// SPDX-License-Identifier: MIT
// Pano5250 — Autonomous 24-bit IDT ICS307M-02LF Clock Synthesizer Configurator
//
// Runtime-selectable configuration words for 24.000 MHz reference input:
//   2'd0: 1440x800@59.91Hz  94.000 MHz  CFG=24'h31138A (OD=2,  V=47, R=12) ticks~15401
//   2'd1:  720x400@70.08Hz  28.320 MHz  CFG=24'h301988 (OD=10, V=59, R=10) ticks~ 4640
//   2'd2: 1280x960@60.00Hz 108.000 MHz  CFG=24'h31170A (OD=2,  V=54, R=12) ticks~17695
//   2'd3:  640x480@60.00Hz  25.200 MHz  CFG=24'h30260E (OD=10, V=84, R=16) ticks~ 4129
//
// Waits for synchronized usb_locked, switches pix_sel early so BUFGMUX settles
// on idt_clk1 before shifting, shifts the selected CFG_WORD twice MSB-first,
// and measures pix_clk / 16 edges over a 65536-cycle clk window.
// Automatically reprograms whenever video_mode changes or lock check fails.

module g1_ics307_cfg #(
    parameter [23:0] CFG_WORD      = 24'h31138A,
    parameter [24:0] WAIT_INIT     = 25'd25000000, // 1.0 s @ 25 MHz
    parameter [24:0] WAIT_STEP     = 25'd625000,   //  25 ms @ 25 MHz
    parameter [24:0] WAIT_LOCK     = 25'd2500000,  // 100 ms @ 25 MHz
    parameter [7:0]  SCLK_HALF     = 8'd62,        // ~200 kHz SCLK @ 25 MHz
    parameter [15:0] PIX_TICKS_MIN = 16'd14600,    // mode 0 lower bound
    parameter [15:0] PIX_TICKS_MAX = 16'd16200     // mode 0 upper bound
) (
    input  wire        clk,
    input  wire        rst,
    input  wire        usb_locked,
    input  wire        pix_clk,
    input  wire [1:0]  video_mode,
    output reg         pix_sel,
    output reg         sclk_r,
    output reg         data_r,
    output reg         strobe_r,
    output reg         cfg_done,
    output reg  [15:0] pix_ticks
);

    localparam [2:0] ST_WAIT_INIT = 3'd0;
    localparam [2:0] ST_SHIFT     = 3'd1;
    localparam [2:0] ST_STROBE    = 3'd2;
    localparam [2:0] ST_WAIT_MID  = 3'd3;
    localparam [2:0] ST_WAIT_LOCK = 3'd4;
    localparam [2:0] ST_DONE      = 3'd5;

    function [23:0] mode_cfg_word;
        input [1:0] m;
        begin
            case (m)
                2'd0:    mode_cfg_word = CFG_WORD;   // 94.000 MHz (1440x800@60)
                2'd1:    mode_cfg_word = 24'h301988; // 28.320 MHz ( 720x400@70)
                2'd2:    mode_cfg_word = 24'h31170A; // 108.000 MHz (1280x960@60)
                default: mode_cfg_word = 24'h30260E; // 25.200 MHz ( 640x480@60)
            endcase
        end
    endfunction

    function [15:0] mode_ticks_min;
        input [1:0] m;
        begin
            case (m)
                2'd0:    mode_ticks_min = PIX_TICKS_MIN;
                2'd1:    mode_ticks_min = 16'd4450;
                2'd2:    mode_ticks_min = 16'd16800;
                default: mode_ticks_min = 16'd3950;
            endcase
        end
    endfunction

    function [15:0] mode_ticks_max;
        input [1:0] m;
        begin
            case (m)
                2'd0:    mode_ticks_max = PIX_TICKS_MAX;
                2'd1:    mode_ticks_max = 16'd4850;
                2'd2:    mode_ticks_max = 16'd18600;
                default: mode_ticks_max = 16'd4320;
            endcase
        end
    endfunction

    // 2-FF synchronizer for DCM USB lock flag
    (* ASYNC_REG = "TRUE" *) reg usb_lock_s0 = 1'b0;
    (* ASYNC_REG = "TRUE" *) reg usb_lock_s1 = 1'b0;
    always @(posedge clk) begin
        if (rst) begin
            usb_lock_s0 <= 1'b0;
            usb_lock_s1 <= 1'b0;
        end else begin
            usb_lock_s0 <= usb_locked;
            usb_lock_s1 <= usb_lock_s0;
        end
    end

    // Pixel clock divide-by-32 (toggle every 16 cycles, safe for 25 MHz sync)
    reg [4:0] pix_div_cnt = 5'd0;
    always @(posedge pix_clk) begin
        pix_div_cnt <= pix_div_cnt + 5'd1;
    end
    wire pix_tog = pix_div_cnt[4];

    (* ASYNC_REG = "TRUE" *) reg pix_tog_s0 = 1'b0;
    (* ASYNC_REG = "TRUE" *) reg pix_tog_s1 = 1'b0;
    (* ASYNC_REG = "TRUE" *) reg pix_tog_s2 = 1'b0;
    reg [15:0] win_cnt  = 16'd0;
    reg [15:0] edge_acc = 16'd0;

    wire pix_edge = pix_tog_s1 ^ pix_tog_s2;

    always @(posedge clk) begin
        if (rst) begin
            pix_tog_s0 <= 1'b0;
            pix_tog_s1 <= 1'b0;
            pix_tog_s2 <= 1'b0;
            win_cnt    <= 16'd0;
            edge_acc   <= 16'd0;
            pix_ticks  <= 16'd0;
        end else begin
            pix_tog_s0 <= pix_tog;
            pix_tog_s1 <= pix_tog_s0;
            pix_tog_s2 <= pix_tog_s1;
            if (win_cnt == 16'hFFFF) begin
                win_cnt   <= 16'd0;
                pix_ticks <= edge_acc + {15'd0, pix_edge};
                edge_acc  <= 16'd0;
            end else begin
                win_cnt  <= win_cnt + 16'd1;
                edge_acc <= edge_acc + {15'd0, pix_edge};
            end
        end
    end

    reg [2:0]  state;
    reg [1:0]  active_mode;
    reg [24:0] wait_cnt;
    reg [7:0]  half_cnt;
    reg [4:0]  bit_idx;
    reg [22:0] shreg;
    reg        clk_phase;
    reg        second_pass;

    wire [23:0] cfg_word_next  = mode_cfg_word(video_mode);
    wire [23:0] cfg_word_retry = mode_cfg_word(active_mode);
    wire [15:0] ticks_min_cur  = mode_ticks_min(active_mode);
    wire [15:0] ticks_max_cur  = mode_ticks_max(active_mode);

    always @(posedge clk) begin
        if (rst) begin
            state       <= ST_WAIT_INIT;
            active_mode <= 2'd0;
            wait_cnt    <= 25'd0;
            half_cnt    <= 8'd0;
            bit_idx     <= 5'd0;
            shreg       <= 23'd0;
            clk_phase   <= 1'b0;
            second_pass <= 1'b0;
            pix_sel     <= 1'b0;
            sclk_r      <= 1'b0;
            data_r      <= 1'b0;
            strobe_r    <= 1'b0;
            cfg_done    <= 1'b0;
        end else begin
            case (state)
                ST_WAIT_INIT: begin
                    sclk_r      <= 1'b0;
                    data_r      <= 1'b0;
                    strobe_r    <= 1'b0;
                    cfg_done    <= 1'b0;
                    active_mode <= video_mode;
                    if (!usb_lock_s1) begin
                        wait_cnt <= 25'd0;
                        pix_sel  <= 1'b0;
                    end else if (wait_cnt >= (WAIT_INIT - 25'd1)) begin
                        wait_cnt    <= 25'd0;
                        half_cnt    <= 8'd0;
                        clk_phase   <= 1'b0;
                        second_pass <= 1'b0;
                        pix_sel     <= 1'b1;
                        shreg       <= cfg_word_next[22:0];
                        data_r      <= cfg_word_next[23];
                        bit_idx     <= 5'd23;
                        state       <= ST_SHIFT;
                    end else begin
                        wait_cnt <= wait_cnt + 25'd1;
                        if (wait_cnt >= (WAIT_INIT >> 2))
                            pix_sel <= 1'b1;
                    end
                end

                ST_SHIFT: begin
                    strobe_r <= 1'b0;
                    if (half_cnt == SCLK_HALF) begin
                        half_cnt <= 8'd0;
                        if (!clk_phase) begin
                            sclk_r    <= 1'b1;
                            clk_phase <= 1'b1;
                        end else begin
                            sclk_r    <= 1'b0;
                            clk_phase <= 1'b0;
                            if (bit_idx == 5'd0) begin
                                state <= ST_STROBE;
                            end else begin
                                bit_idx <= bit_idx - 5'd1;
                                shreg   <= {shreg[21:0], 1'b0};
                                data_r  <= shreg[22];
                            end
                        end
                    end else begin
                        half_cnt <= half_cnt + 8'd1;
                    end
                end

                ST_STROBE: begin
                    sclk_r <= 1'b0;
                    if (half_cnt == SCLK_HALF) begin
                        half_cnt <= 8'd0;
                        if (!clk_phase) begin
                            strobe_r  <= 1'b1;
                            clk_phase <= 1'b1;
                        end else begin
                            strobe_r  <= 1'b0;
                            data_r    <= 1'b0;
                            clk_phase <= 1'b0;
                            wait_cnt  <= 25'd0;
                            state     <= ST_WAIT_MID;
                        end
                    end else begin
                        half_cnt <= half_cnt + 8'd1;
                    end
                end

                ST_WAIT_MID: begin
                    sclk_r   <= 1'b0;
                    data_r   <= 1'b0;
                    strobe_r <= 1'b0;
                    if (wait_cnt >= (WAIT_STEP - 25'd1)) begin
                        wait_cnt  <= 25'd0;
                        half_cnt  <= 8'd0;
                        clk_phase <= 1'b0;
                        if (video_mode != active_mode) begin
                            active_mode <= video_mode;
                            second_pass <= 1'b0;
                            shreg       <= cfg_word_next[22:0];
                            data_r      <= cfg_word_next[23];
                            bit_idx     <= 5'd23;
                            state       <= ST_SHIFT;
                        end else if (!second_pass) begin
                            second_pass <= 1'b1;
                            shreg       <= cfg_word_retry[22:0];
                            data_r      <= cfg_word_retry[23];
                            bit_idx     <= 5'd23;
                            state       <= ST_SHIFT;
                        end else begin
                            state <= ST_WAIT_LOCK;
                        end
                    end else begin
                        wait_cnt <= wait_cnt + 25'd1;
                    end
                end

                ST_WAIT_LOCK: begin
                    sclk_r   <= 1'b0;
                    data_r   <= 1'b0;
                    strobe_r <= 1'b0;
                    if (video_mode != active_mode) begin
                        active_mode <= video_mode;
                        cfg_done    <= 1'b0;
                        wait_cnt    <= 25'd0;
                        half_cnt    <= 8'd0;
                        clk_phase   <= 1'b0;
                        second_pass <= 1'b0;
                        shreg       <= cfg_word_next[22:0];
                        data_r      <= cfg_word_next[23];
                        bit_idx     <= 5'd23;
                        state       <= ST_SHIFT;
                    end else if (wait_cnt >= (WAIT_LOCK - 25'd1)) begin
                        wait_cnt <= 25'd0;
                        if ((pix_ticks >= ticks_min_cur) && (pix_ticks <= ticks_max_cur)) begin
                            cfg_done <= 1'b1;
                            state    <= ST_DONE;
                        end else begin
                            half_cnt    <= 8'd0;
                            clk_phase   <= 1'b0;
                            second_pass <= 1'b0;
                            shreg       <= cfg_word_retry[22:0];
                            data_r      <= cfg_word_retry[23];
                            bit_idx     <= 5'd23;
                            state       <= ST_SHIFT;
                        end
                    end else begin
                        wait_cnt <= wait_cnt + 25'd1;
                    end
                end

                default: begin
                    sclk_r   <= 1'b0;
                    data_r   <= 1'b0;
                    strobe_r <= 1'b0;
                    pix_sel  <= 1'b1;
                    if (video_mode != active_mode) begin
                        active_mode <= video_mode;
                        cfg_done    <= 1'b0;
                        wait_cnt    <= 25'd0;
                        half_cnt    <= 8'd0;
                        clk_phase   <= 1'b0;
                        second_pass <= 1'b0;
                        shreg       <= cfg_word_next[22:0];
                        data_r      <= cfg_word_next[23];
                        bit_idx     <= 5'd23;
                        state       <= ST_SHIFT;
                    end else begin
                        cfg_done <= 1'b1;
                    end
                end
            endcase
        end
    end

endmodule
