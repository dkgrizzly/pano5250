// SPDX-License-Identifier: MIT
// Pano5250 — Clean-room WM8750 I2S audio tone (bell/keyclick) and I2C bitbang
//
// Register map:
//   +0x00 CTRL      [0]=bell_trig (W1S), [1]=click_trig (W1S), [2]=active (RO),
//                   [3]=mute
//   +0x04 TONE_DIV  [15:0] Sample-rate half-period divider for square tone
//   +0x08 DURATION  [19:0] Duration in audio sample ticks
//   +0x0C I2C_GPIO  [0]=scl_out, [1]=sda_out, [2]=scl_in (RO), [3]=sda_in (RO)

module pano5250_audio #(
    parameter [15:0] BCLK_DIV = 16'd16
) (
    input  wire        clk,
    input  wire        rst,

    input  wire        sel,
    input  wire [3:0]  addr,
    input  wire        we,
    input  wire [31:0] wdata,
    output reg  [31:0] rdata,

    output reg         i2s_bclk,
    output reg         i2s_daclrc,
    output reg         i2s_dacdat,

    output reg         i2c_scl_o,
    output reg         i2c_sda_o,
    input  wire        i2c_scl_i,
    input  wire        i2c_sda_i
);

    reg [15:0] tone_div;
    reg [19:0] dur_cfg;
    reg        mute;
    reg [19:0] dur_cnt;
    reg [15:0] tone_cnt;
    reg        tone_pol;
    reg        active;

    reg [15:0] bclk_cnt;
    reg [4:0]  bit_idx;   // 0..31 per stereo sample frame (16L + 16R)
    reg [15:0] cur_sample;

    wire _unused_ok = |addr[1:0] | |wdata[31:20];

    always @(posedge clk) begin
        if (rst) begin
            tone_div   <= 16'd27;      // ~880 Hz at 48 kHz
            dur_cfg    <= 20'd7200;    // 150 ms at 48 kHz
            mute       <= 1'b0;
            dur_cnt    <= 20'd0;
            tone_cnt   <= 16'd0;
            tone_pol   <= 1'b0;
            active     <= 1'b0;
            bclk_cnt   <= 16'd0;
            bit_idx    <= 5'd0;
            cur_sample <= 16'd0;
            i2s_bclk   <= 1'b0;
            i2s_daclrc <= 1'b0;
            i2s_dacdat <= 1'b0;
            i2c_scl_o  <= 1'b1;
            i2c_sda_o  <= 1'b1;
        end else begin
            // MMIO writes
            if (sel && we) begin
                case (addr[3:2])
                    2'd0: begin
                        mute <= wdata[3];
                        if (wdata[0]) begin
                            // Bell trigger
                            dur_cnt  <= dur_cfg;
                            tone_cnt <= 16'd0;
                            active   <= 1'b1;
                        end else if (wdata[1]) begin
                            // Short mechanical keyclick burst
                            dur_cnt  <= (dur_cfg > 20'd64) ? 20'd64 : dur_cfg;
                            tone_cnt <= 16'd0;
                            active   <= 1'b1;
                        end
                    end
                    2'd1: tone_div <= wdata[15:0];
                    2'd2: dur_cfg  <= wdata[19:0];
                    2'd3: begin
                        i2c_scl_o <= wdata[0];
                        i2c_sda_o <= wdata[1];
                    end
                    default: ;
                endcase
            end

            // I2S master clock and frame shift (16-bit L + 16-bit R)
            if (bclk_cnt == BCLK_DIV - 16'd1) begin
                bclk_cnt <= 16'd0;
                i2s_bclk <= ~i2s_bclk;

                if (i2s_bclk) begin
                    // Falling edge: update LRC and DACDAT
                    i2s_daclrc <= bit_idx[4];
                    if (bit_idx[3:0] == 4'd0) begin
                        cur_sample <= (active && !mute) ? (tone_pol ? 16'h4000 : 16'hC000) : 16'h0000;
                        i2s_dacdat <= (active && !mute) ? (tone_pol ? 1'b0 : 1'b1) : 1'b0;
                    end else begin
                        i2s_dacdat <= cur_sample[4'd15 - bit_idx[3:0]];
                    end

                    if (bit_idx == 5'd31) begin
                        bit_idx <= 5'd0;
                        if (active) begin
                            if (dur_cnt == 20'd0) begin
                                active <= 1'b0;
                            end else begin
                                dur_cnt <= dur_cnt - 20'd1;
                            end
                            if (tone_cnt == tone_div) begin
                                tone_cnt <= 16'd0;
                                tone_pol <= ~tone_pol;
                            end else begin
                                tone_cnt <= tone_cnt + 16'd1;
                            end
                        end
                    end else begin
                        bit_idx <= bit_idx + 5'd1;
                    end
                end
            end else begin
                bclk_cnt <= bclk_cnt + 16'd1;
            end
        end
    end

    always @(*) begin
        case (addr[3:2])
            2'd0:    rdata = {28'd0, mute, active, 2'b00};
            2'd1:    rdata = {16'd0, tone_div};
            2'd2:    rdata = {12'd0, dur_cfg};
            2'd3:    rdata = {28'd0, i2c_sda_i, i2c_scl_i, i2c_sda_o, i2c_scl_o};
            default: rdata = 32'd0;
        endcase
    end

endmodule
