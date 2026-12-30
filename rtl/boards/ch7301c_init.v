// SPDX-License-Identifier: MIT
// Pano5250 — Clean-room CH7301C I2C initializer (100 kHz open-drain master)
//
// Initializes Chrontel CH7301C DVI encoders at 7-bit addresses 0x76 (DVI0)
// and 0x75 (DVI1, NACK tolerated if unpopulated) for 12-bit DDR RGB888 output
// at pixel clocks above 65 MHz (1280x1024@60Hz).

module ch7301c_init #(
    parameter [15:0] QBIT_DIV = 16'd125,    // 50 MHz / (4 * 125) = 100 kHz SCL
    parameter [19:0] STARTUP_DELAY = 20'd250000 // 5 ms at 50 MHz
) (
    input  wire clk,
    input  wire rst,
    output reg  scl_oe,   // 1 = pull SCL low, 0 = release
    output reg  sda_oe,   // 1 = pull SDA low, 0 = release
    input  wire scl_i,
    input  wire sda_i,
    output reg  init_done
);

    wire _unused_ok = scl_i | sda_i;

    // 8 register writes per chip x 2 chips (0x76 then 0x75) = 16 entries
    reg [4:0] step_idx;
    reg [7:0] cur_addr_wr;
    reg [7:0] cur_reg;
    reg [7:0] cur_val;

    always @(*) begin
        cur_addr_wr = step_idx[3] ? 8'hEA : 8'hEC; // 0x75<<1 or 0x76<<1
        case (step_idx[2:0])
            3'd0: begin cur_reg = 8'h49; cur_val = 8'hC0; end // DVI active, DAC power down
            3'd1: begin cur_reg = 8'h1C; cur_val = 8'h00; end // 1x input clock, DDR
            3'd2: begin cur_reg = 8'h1D; cur_val = 8'h48; end // Input clock delay (neutral center-aligned)
            3'd3: begin cur_reg = 8'h1F; cur_val = 8'h80; end // 12-bit DDR RGB888 (IDF=0)
            3'd4: begin cur_reg = 8'h21; cur_val = 8'h09; end // HSYNC/VSYNC pass-through
            3'd5: begin cur_reg = 8'h33; cur_val = 8'h06; end // PLL/TP (>65 MHz)
            3'd6: begin cur_reg = 8'h34; cur_val = 8'h26; end // PLL charge pump (>65 MHz)
            default: begin cur_reg = 8'h36; cur_val = 8'hA0; end // PLL filter (>65 MHz)
        endcase
    end

    // Top-level sequencer
    localparam [2:0] ST_DELAY   = 3'd0;
    localparam [2:0] ST_START   = 3'd1;
    localparam [2:0] ST_BYTE    = 3'd2;
    localparam [2:0] ST_ACK     = 3'd3;
    localparam [2:0] ST_STOP    = 3'd4;
    localparam [2:0] ST_GAP     = 3'd5;
    localparam [2:0] ST_DONE    = 3'd6;

    reg [2:0]  st;
    reg [19:0] dly_cnt;
    reg [15:0] q_cnt;
    reg [1:0]  q_phase;
    reg [1:0]  byte_sel; // 0=addr, 1=reg, 2=val
    reg [2:0]  bit_idx;  // 7..0
    reg [7:0]  tx_byte;

    wire q_tick = (q_cnt == QBIT_DIV - 16'd1);

    always @(posedge clk) begin
        if (rst) begin
            st        <= ST_DELAY;
            dly_cnt   <= 20'd0;
            q_cnt     <= 16'd0;
            q_phase   <= 2'd0;
            step_idx  <= 5'd0;
            byte_sel  <= 2'd0;
            bit_idx   <= 3'd7;
            tx_byte   <= 8'hEC;
            scl_oe    <= 1'b0;
            sda_oe    <= 1'b0;
            init_done <= 1'b0;
        end else begin
            case (st)
                ST_DELAY: begin
                    scl_oe <= 1'b0;
                    sda_oe <= 1'b0;
                    if (dly_cnt == STARTUP_DELAY) begin
                        dly_cnt  <= 20'd0;
                        q_cnt    <= 16'd0;
                        q_phase  <= 2'd0;
                        byte_sel <= 2'd0;
                        st       <= ST_START;
                    end else begin
                        dly_cnt <= dly_cnt + 20'd1;
                    end
                end

                ST_START: begin
                    if (q_tick) begin
                        q_cnt <= 16'd0;
                        case (q_phase)
                            2'd0: begin scl_oe <= 1'b0; sda_oe <= 1'b0; q_phase <= 2'd1; end
                            2'd1: begin scl_oe <= 1'b0; sda_oe <= 1'b1; q_phase <= 2'd2; end // SDA falls while SCL high
                            2'd2: begin scl_oe <= 1'b1; sda_oe <= 1'b1; q_phase <= 2'd0;
                                        tx_byte <= cur_addr_wr; bit_idx <= 3'd7; byte_sel <= 2'd0;
                                        st <= ST_BYTE; end
                            default: q_phase <= 2'd0;
                        endcase
                    end else q_cnt <= q_cnt + 16'd1;
                end

                ST_BYTE: begin
                    if (q_tick) begin
                        q_cnt <= 16'd0;
                        case (q_phase)
                            2'd0: begin scl_oe <= 1'b1; sda_oe <= ~tx_byte[bit_idx]; q_phase <= 2'd1; end
                            2'd1: begin scl_oe <= 1'b0; q_phase <= 2'd2; end
                            2'd2: begin scl_oe <= 1'b0; q_phase <= 2'd3; end
                            2'd3: begin
                                scl_oe  <= 1'b1;
                                q_phase <= 2'd0;
                                if (bit_idx == 3'd0) begin
                                    st <= ST_ACK;
                                end else begin
                                    bit_idx <= bit_idx - 3'd1;
                                end
                            end
                        endcase
                    end else q_cnt <= q_cnt + 16'd1;
                end

                ST_ACK: begin
                    if (q_tick) begin
                        q_cnt <= 16'd0;
                        case (q_phase)
                            2'd0: begin scl_oe <= 1'b1; sda_oe <= 1'b0; q_phase <= 2'd1; end // release SDA
                            2'd1: begin scl_oe <= 1'b0; q_phase <= 2'd2; end
                            2'd2: begin scl_oe <= 1'b0; q_phase <= 2'd3; end
                            2'd3: begin
                                scl_oe  <= 1'b1;
                                q_phase <= 2'd0;
                                if (byte_sel == 2'd0) begin
                                    byte_sel <= 2'd1; tx_byte <= cur_reg; bit_idx <= 3'd7; st <= ST_BYTE;
                                end else if (byte_sel == 2'd1) begin
                                    byte_sel <= 2'd2; tx_byte <= cur_val; bit_idx <= 3'd7; st <= ST_BYTE;
                                end else begin
                                    st <= ST_STOP;
                                end
                            end
                        endcase
                    end else q_cnt <= q_cnt + 16'd1;
                end

                ST_STOP: begin
                    if (q_tick) begin
                        q_cnt <= 16'd0;
                        case (q_phase)
                            2'd0: begin scl_oe <= 1'b1; sda_oe <= 1'b1; q_phase <= 2'd1; end
                            2'd1: begin scl_oe <= 1'b0; sda_oe <= 1'b1; q_phase <= 2'd2; end
                            2'd2: begin scl_oe <= 1'b0; sda_oe <= 1'b0; q_phase <= 2'd0; // SDA rises while SCL high
                                        dly_cnt <= 20'd0; st <= ST_GAP; end
                            default: q_phase <= 2'd0;
                        endcase
                    end else q_cnt <= q_cnt + 16'd1;
                end

                ST_GAP: begin
                    scl_oe <= 1'b0;
                    sda_oe <= 1'b0;
                    if (dly_cnt == {4'd0, QBIT_DIV} << 3) begin
                        dly_cnt <= 20'd0;
                        if (step_idx == 5'd15) begin
                            st <= ST_DONE;
                        end else begin
                            step_idx <= step_idx + 5'd1;
                            st <= ST_START;
                        end
                    end else dly_cnt <= dly_cnt + 20'd1;
                end

                ST_DONE: begin
                    scl_oe    <= 1'b0;
                    sda_oe    <= 1'b0;
                    init_done <= 1'b1;
                end

                default: st <= ST_DONE;
            endcase
        end
    end

endmodule
