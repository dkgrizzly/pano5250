// SPDX-License-Identifier: MIT
// Pano5250 — Autonomous 24-bit IDT ICS307M-02LF Clock Synthesizer Configurator
//
// Default configuration word (24'h31170A) for 24.000 MHz reference input:
//   C1:C0 = 00, TTL = 1, F1:F0 = 10 (CLK2 off), S2:S0 = 001 (OD = 2)
//   VDW = 46 (V = 54), RDW = 10 (R = 12)
//   f_CLK1 = 24.000 MHz * 2 * 54 / (12 * 2) = 108.000000 MHz (exact)
//
// Waits for synchronized usb_locked, switches pix_sel early so BUFGMUX settles
// on idt_clk1 before shifting, shifts CFG_WORD twice MSB-first, and measures
// pix_clk / 16 edges over a 65536-cycle clk window (17695 ticks @ 108 MHz).
// Retries automatically until pix_ticks is inside the target frequency window.

module g1_ics307_cfg #(
    parameter [23:0] CFG_WORD      = 24'h31170A,
    parameter [24:0] WAIT_INIT     = 25'd25000000, // 1.0 s @ 25 MHz
    parameter [24:0] WAIT_STEP     = 25'd625000,   //  25 ms @ 25 MHz
    parameter [24:0] WAIT_LOCK     = 25'd2500000,  // 100 ms @ 25 MHz
    parameter [7:0]  SCLK_HALF     = 8'd62,        // ~200 kHz SCLK @ 25 MHz
    parameter [15:0] PIX_TICKS_MIN = 16'd16000,    // ~97.7 MHz @ 25 MHz window
    parameter [15:0] PIX_TICKS_MAX = 16'd19500     // ~119.0 MHz @ 25 MHz window
) (
    input  wire        clk,
    input  wire        rst,
    input  wire        usb_locked,
    input  wire        pix_clk,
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

    // Pixel clock divide-by-32 (toggle every 16 cycles = 6.75 MHz @ 108 MHz, safe for 25 MHz sync)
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
    reg [24:0] wait_cnt;
    reg [7:0]  half_cnt;
    reg [4:0]  bit_idx;
    reg [22:0] shreg;
    reg        clk_phase;
    reg        second_pass;

    always @(posedge clk) begin
        if (rst) begin
            state       <= ST_WAIT_INIT;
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
                    sclk_r   <= 1'b0;
                    data_r   <= 1'b0;
                    strobe_r <= 1'b0;
                    cfg_done <= 1'b0;
                    if (!usb_lock_s1) begin
                        wait_cnt <= 25'd0;
                        pix_sel  <= 1'b0;
                    end else if (wait_cnt >= (WAIT_INIT - 25'd1)) begin
                        wait_cnt    <= 25'd0;
                        half_cnt    <= 8'd0;
                        clk_phase   <= 1'b0;
                        second_pass <= 1'b0;
                        pix_sel     <= 1'b1;
                        shreg       <= CFG_WORD[22:0];
                        data_r      <= CFG_WORD[23];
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
                        wait_cnt <= 25'd0;
                        if (!second_pass) begin
                            second_pass <= 1'b1;
                            half_cnt    <= 8'd0;
                            clk_phase   <= 1'b0;
                            shreg       <= CFG_WORD[22:0];
                            data_r      <= CFG_WORD[23];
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
                    if (wait_cnt >= (WAIT_LOCK - 25'd1)) begin
                        wait_cnt <= 25'd0;
                        if ((pix_ticks >= PIX_TICKS_MIN) && (pix_ticks <= PIX_TICKS_MAX)) begin
                            cfg_done <= 1'b1;
                            state    <= ST_DONE;
                        end else begin
                            half_cnt    <= 8'd0;
                            clk_phase   <= 1'b0;
                            second_pass <= 1'b0;
                            shreg       <= CFG_WORD[22:0];
                            data_r      <= CFG_WORD[23];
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
                    cfg_done <= 1'b1;
                end
            endcase
        end
    end

endmodule
