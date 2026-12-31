// SPDX-License-Identifier: MIT
// Pano5250 — Clean-room NXP ISP1760BE 16-bit Async Parallel Bus Bridge + USB2513 Open-Drain I2C
//
// Portable Verilog (no Xilinx primitives; bidirectional pad IOBUFs live in the board wrapper).
// Adapted from David Kuder's G1 ISP1760BE bridge and relicensed under MIT.
//
// Address map inside 0x3000_0000 .. 0x3004_000F (addr[18:0]):
//   addr[18] == 0: ISP1760BE 16-bit async parallel register/SRAM window
//   addr[18] == 1: Local bridge CSRs (0x3004_0000..0x3004_000F)
//     +0x00 USB_BRIDGE_CTRL [2:0] reg_ws, [5:3] mem_rd_ws, [8:6] mem_wr_ws, [10:9] rec_ws
//     +0x04 USB_BRIDGE_STAT [0] dcm_locked, [1] usb_irq, [2] uhub_hs_ind, [3] scl, [4] sda
//     +0x08 UHUB_I2C_OUT    [0] uhub_scl_oe_n, [1] uhub_sda_oe_n

module pano5250_isp1760_bridge #(
    parameter integer CLK_MHZ = 25
) (
    input  wire        clk,
    input  wire        rst,
    input  wire        usb_dcm_locked,

    // SoC synchronous memory bus (valid held steady until ready == 1)
    input  wire        sel,
    input  wire [18:0] addr,
    input  wire [31:0] wdata,
    input  wire [3:0]  wstrb,
    output reg  [31:0] rdata,
    output wire        ready,

    // NXP ISP1760BE 16-bit async parallel host interface
    output reg         usb_cs_n,
    output reg         usb_rd_n,
    output reg         usb_wr_n,
    input  wire        usb_irq,
    output reg  [17:1] usb_a,
    (* IOB = "FALSE" *) output reg  [15:0] usb_d_o,
    input  wire [15:0] usb_d_i,
    (* IOB = "FALSE" *) output reg         usb_d_oe,

    // SMSC USB2513 hub open-drain SMBus/I2C & status
    input  wire        uhub_hs_ind,
    output reg         uhub_scl_oe_n,
    input  wire        uhub_scl_i,
    output reg         uhub_sda_oe_n,
    input  wire        uhub_sda_i
);

    localparam [2:0] DEF_REG_WS    = 3'd3;
    localparam [2:0] DEF_MEM_RD_WS = 3'd4;
    localparam [2:0] DEF_MEM_WR_WS = 3'd3;

    localparam [2:0]
        ST_IDLE    = 3'd0,
        ST_SETUP   = 3'd1,
        ST_STROBE  = 3'd2,
        ST_WR_HOLD = 3'd3,
        ST_RECOVER = 3'd4,
        ST_DONE    = 3'd5;

    reg [1:0] usb_irq_sync;
    reg [1:0] uhub_hs_sync;
    reg [1:0] uhub_scl_sync;
    reg [1:0] uhub_sda_sync;
    reg [1:0] dcm_lock_sync;

    reg [2:0] cfg_reg_ws;
    reg [2:0] cfg_mem_rd_ws;
    reg [2:0] cfg_mem_wr_ws;
    reg [1:0] cfg_rec_ws;

    reg [2:0]  state;
    reg        ext_done;
    (* IOB = "FALSE" *) reg [31:0] ext_rdata;
    reg [31:0] ext_wdata;
    reg [17:1] ext_addr;
    reg        ext_write;
    reg        ext_word32;
    reg        ext_hi_phase;
    reg        ext_is_mem;
    reg [2:0]  ws_cnt;

    wire is_local_csr = addr[18];
    wire bus_we       = |wstrb;
    wire req_word32   = bus_we ? (wstrb == 4'b1111) : 1'b1;
    wire req_hi_half  = (wstrb[3:2] != 2'b00) && (wstrb[1:0] == 2'b00);
    wire [17:1] req_a17_1 = req_word32 ? {addr[17:2], 1'b0} : {addr[17:2], req_hi_half};

    wire [2:0] cur_ws_raw = ext_write ? (ext_is_mem ? cfg_mem_wr_ws : cfg_reg_ws)
                                      : (ext_is_mem ? cfg_mem_rd_ws : cfg_reg_ws);
    wire [2:0] cur_ws_eff = (cur_ws_raw == 3'd0) ? 3'd1 : cur_ws_raw;
    wire [2:0] rec_ws_eff = (cfg_rec_ws == 2'd0) ? 3'd1 : {1'b0, cfg_rec_ws};

    wire [31:0] bridge_ctrl_word = {
        21'd0,
        cfg_rec_ws,
        cfg_mem_wr_ws,
        cfg_mem_rd_ws,
        cfg_reg_ws
    };

    wire [31:0] bridge_stat_word = {
        27'd0,
        uhub_sda_sync[1],
        uhub_scl_sync[1],
        uhub_hs_sync[1],
        usb_irq_sync[1],
        dcm_lock_sync[1]
    };

    assign ready = sel && (is_local_csr || ext_done);

    wire _unused_ok = addr[0] | addr[1] | ext_addr[1] | |wdata[31:11] | |ext_wdata[15:0] | (CLK_MHZ == 0);

    always @(*) begin
        if (is_local_csr) begin
            case (addr[3:2])
                2'd0:    rdata = bridge_ctrl_word;
                2'd1:    rdata = bridge_stat_word;
                2'd2:    rdata = {30'd0, uhub_sda_oe_n, uhub_scl_oe_n};
                default: rdata = 32'd0;
            endcase
        end else begin
            rdata = ext_rdata;
        end
    end

    always @(posedge clk) begin
        if (rst) begin
            usb_irq_sync  <= 2'b11;
            uhub_hs_sync  <= 2'b00;
            uhub_scl_sync <= 2'b11;
            uhub_sda_sync <= 2'b11;
            dcm_lock_sync <= 2'b00;

            cfg_reg_ws    <= DEF_REG_WS;
            cfg_mem_rd_ws <= DEF_MEM_RD_WS;
            cfg_mem_wr_ws <= DEF_MEM_WR_WS;
            cfg_rec_ws    <= 2'd2;
            uhub_scl_oe_n <= 1'b1;
            uhub_sda_oe_n <= 1'b1;

            state         <= ST_IDLE;
            ext_done      <= 1'b0;
            ext_rdata     <= 32'd0;
            ext_wdata     <= 32'd0;
            ext_addr      <= 17'd0;
            ext_write     <= 1'b0;
            ext_word32    <= 1'b0;
            ext_hi_phase  <= 1'b0;
            ext_is_mem    <= 1'b0;
            ws_cnt        <= 3'd0;

            usb_cs_n      <= 1'b1;
            usb_rd_n      <= 1'b1;
            usb_wr_n      <= 1'b1;
            usb_a         <= 17'd0;
            usb_d_o       <= 16'd0;
            usb_d_oe      <= 1'b0;
        end else begin
            usb_irq_sync  <= {usb_irq_sync[0], usb_irq};
            uhub_hs_sync  <= {uhub_hs_sync[0], uhub_hs_ind};
            uhub_scl_sync <= {uhub_scl_sync[0], uhub_scl_i};
            uhub_sda_sync <= {uhub_sda_sync[0], uhub_sda_i};
            dcm_lock_sync <= {dcm_lock_sync[0], usb_dcm_locked};

            if (sel && is_local_csr && bus_we) begin
                case (addr[3:2])
                    2'd0: begin
                        cfg_reg_ws    <= wdata[2:0];
                        cfg_mem_rd_ws <= wdata[5:3];
                        cfg_mem_wr_ws <= wdata[8:6];
                        cfg_rec_ws    <= wdata[10:9];
                    end
                    2'd2: begin
                        uhub_scl_oe_n <= wdata[0];
                        uhub_sda_oe_n <= wdata[1];
                    end
                    default: ;
                endcase
            end

            case (state)
                ST_IDLE: begin
                    ext_done <= 1'b0;
                    usb_cs_n <= 1'b1;
                    usb_rd_n <= 1'b1;
                    usb_wr_n <= 1'b1;
                    usb_d_oe <= 1'b0;

                    if (sel && !is_local_csr) begin
                        ext_addr     <= req_a17_1;
                        ext_wdata    <= wdata;
                        ext_write    <= bus_we;
                        ext_word32   <= req_word32;
                        ext_hi_phase <= 1'b0;
                        ext_is_mem   <= (addr[17:10] != 8'd0);
                        usb_a        <= req_a17_1;
                        usb_cs_n     <= 1'b0;
                        if (bus_we) begin
                            usb_d_o  <= (req_word32 || !req_a17_1[1]) ? wdata[15:0] : wdata[31:16];
                            usb_d_oe <= 1'b1;
                        end
                        state <= ST_SETUP;
                    end
                end

                ST_SETUP: begin
                    usb_rd_n <= ext_write;
                    usb_wr_n <= !ext_write;
                    ws_cnt   <= cur_ws_eff;
                    state    <= ST_STROBE;
                end

                ST_STROBE: begin
                    if (ws_cnt != 3'd1) begin
                        ws_cnt <= ws_cnt - 3'd1;
                    end else if (ext_write) begin
                        usb_wr_n <= 1'b1;
                        state    <= ST_WR_HOLD;
                    end else begin
                        if (!ext_word32)
                            ext_rdata <= {usb_d_i, usb_d_i};
                        else if (!ext_hi_phase)
                            ext_rdata[15:0] <= usb_d_i;
                        else
                            ext_rdata[31:16] <= usb_d_i;
                        usb_rd_n <= 1'b1;
                        usb_cs_n <= 1'b1;
                        ws_cnt   <= rec_ws_eff;
                        state    <= ST_RECOVER;
                    end
                end

                ST_WR_HOLD: begin
                    usb_cs_n <= 1'b1;
                    usb_d_oe <= 1'b0;
                    ws_cnt   <= rec_ws_eff;
                    state    <= ST_RECOVER;
                end

                ST_RECOVER: begin
                    if (ws_cnt != 3'd1) begin
                        ws_cnt <= ws_cnt - 3'd1;
                    end else if (ext_word32 && !ext_hi_phase) begin
                        ext_hi_phase <= 1'b1;
                        ext_addr[1]  <= 1'b1;
                        usb_a        <= {ext_addr[17:2], 1'b1};
                        usb_cs_n     <= 1'b0;
                        if (ext_write) begin
                            usb_d_o  <= ext_wdata[31:16];
                            usb_d_oe <= 1'b1;
                        end
                        state <= ST_SETUP;
                    end else begin
                        ext_done <= 1'b1;
                        state    <= ST_DONE;
                    end
                end

                ST_DONE: begin
                    ext_done <= 1'b0;
                    state    <= ST_IDLE;
                end

                default: begin
                    ext_done <= 1'b0;
                    state    <= ST_IDLE;
                end
            endcase
        end
    end

endmodule
