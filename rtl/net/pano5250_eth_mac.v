// SPDX-License-Identifier: MIT
// Pano5250 — Clean-room Ethernet MAC with IEEE 802.3 CRC-32 and 2 KB TX/RX FIFOs
//
// Accepts both EtherType >= 0x0600 (ARP/IPv4) and IEEE 802.3 length <= 1500
// (raw IEEE 802.2 LLC2) frames. Drops RX frames with invalid CRC-32.
//
// Register map:
//   +0x00 CTRL    [0]=tx_en, [1]=rx_en, [2]=loopback
//   +0x04 STATUS  [0]=tx_busy, [1]=rx_frame_ready, [2]=rx_crc_err_sticky
//   +0x08 TX_DATA [7:0] Write appends byte to TX FIFO
//   +0x0C TX_CTRL [0]=start_tx (W1S), [1]=clear_tx (W1S)
//   +0x10 RX_DATA [7:0] Read pops next byte from RX FIFO
//   +0x14 RX_LEN  [11:0] Read returns latched RX frame length (excl. 4B FCS);
//                 Write clears rx_frame_ready and rx_crc_err_sticky

module pano5250_eth_mac (
    input  wire        clk,
    input  wire        rst,

    // MMIO bus
    input  wire        sel,
    input  wire [4:0]  addr,
    input  wire        we,
    input  wire [31:0] wdata,
    output reg  [31:0] rdata,

    // PHY byte-stream interface (GMII 8-bit; external adapter handles 4-bit MII)
    output reg         tx_en,
    output reg  [7:0]  txd,
    input  wire        rx_dv,
    input  wire [7:0]  rxd
);

    // IEEE 802.3 CRC-32 byte update (reflected poly 0xEDB88320)
    function [31:0] crc32_byte;
        input [31:0] crc_in;
        input [7:0]  data_in;
        integer i;
        reg [31:0] c;
        begin
            c = crc_in ^ {24'd0, data_in};
            for (i = 0; i < 8; i = i + 1) begin
                if (c[0])
                    c = (c >> 1) ^ 32'hEDB8_8320;
                else
                    c = c >> 1;
            end
            crc32_byte = c;
        end
    endfunction

    // Control registers
    reg ctrl_tx_en;
    reg ctrl_rx_en;
    reg ctrl_loopback;

    // 2 KB TX & RX RAMs (infer 1 BRAM each)
    reg [7:0] tx_buf [0:2047];
    reg [7:0] rx_buf [0:2047];

    // TX state machine
    localparam [1:0] TX_IDLE = 2'd0;
    localparam [1:0] TX_PRE  = 2'd1;
    localparam [1:0] TX_DATA = 2'd2;
    localparam [1:0] TX_FCS  = 2'd3;

    reg [1:0]  tx_state;
    reg [10:0] tx_wr_ptr;
    reg [10:0] tx_rd_ptr;
    reg [10:0] tx_len;
    reg [2:0]  tx_cnt;
    reg [31:0] tx_crc;
    reg [7:0]  tx_mem_q;
    reg        tx_wait_rd;

    // RX state machine
    reg        rx_in_frame;
    reg [10:0] rx_wr_ptr;
    reg [10:0] rx_rd_ptr;
    reg [10:0] rx_frame_len;
    reg        rx_frame_ready;
    reg        rx_crc_err_sticky;
    reg [31:0] rx_crc;
    reg [2:0]  rx_pre_ok;
    reg        rx_sfd_seen;
    reg [7:0]  rx_mem_q;

    // Internal loopback mux
    wire       eff_rx_dv = ctrl_loopback ? tx_en : rx_dv;
    wire [7:0] eff_rxd   = ctrl_loopback ? txd   : rxd;

    wire tx_busy = (tx_state != TX_IDLE);
    wire [31:0] tx_crc_next = crc32_byte(tx_crc, tx_mem_q);
    wire [31:0] rx_crc_next = crc32_byte(rx_crc, eff_rxd);
    wire _unused_ok = |addr[1:0] | |wdata[31:8];

    always @(posedge clk) begin
        if (rst) begin
            ctrl_tx_en        <= 1'b1;
            ctrl_rx_en        <= 1'b1;
            ctrl_loopback     <= 1'b0;
            tx_state          <= TX_IDLE;
            tx_wr_ptr         <= 11'd0;
            tx_rd_ptr         <= 11'd0;
            tx_len            <= 11'd0;
            tx_cnt            <= 3'd0;
            tx_crc            <= 32'hFFFF_FFFF;
            tx_en             <= 1'b0;
            txd               <= 8'd0;
            tx_mem_q          <= 8'd0;
            tx_wait_rd        <= 1'b0;
            rx_in_frame       <= 1'b0;
            rx_wr_ptr         <= 11'd0;
            rx_rd_ptr         <= 11'd0;
            rx_frame_len      <= 11'd0;
            rx_frame_ready    <= 1'b0;
            rx_crc_err_sticky <= 1'b0;
            rx_crc            <= 32'hFFFF_FFFF;
            rx_pre_ok         <= 3'd0;
            rx_sfd_seen       <= 1'b0;
            rx_mem_q          <= 8'd0;
        end else begin
            // Synchronous reads for BRAM inference
            tx_mem_q <= tx_buf[tx_rd_ptr];
            rx_mem_q <= rx_buf[rx_rd_ptr];

            // MMIO writes
            if (sel && we) begin
                case (addr[4:2])
                    3'd0: begin
                        ctrl_tx_en    <= wdata[0];
                        ctrl_rx_en    <= wdata[1];
                        ctrl_loopback <= wdata[2];
                    end
                    3'd2: begin
                        if (!tx_busy) begin
                            tx_buf[tx_wr_ptr] <= wdata[7:0];
                            tx_wr_ptr <= tx_wr_ptr + 11'd1;
                        end
                    end
                    3'd3: begin
                        if (wdata[1]) begin
                            tx_wr_ptr <= 11'd0;
                            tx_state  <= TX_IDLE;
                            tx_en     <= 1'b0;
                        end else if (wdata[0] && !tx_busy && ctrl_tx_en && (tx_wr_ptr != 11'd0)) begin
                            tx_len     <= tx_wr_ptr;
                            tx_rd_ptr  <= 11'd0;
                            tx_cnt     <= 3'd0;
                            tx_crc     <= 32'hFFFF_FFFF;
                            tx_state   <= TX_PRE;
                            tx_wait_rd <= 1'b0;
                        end
                    end
                    3'd5: begin
                        rx_frame_ready    <= 1'b0;
                        rx_crc_err_sticky <= 1'b0;
                        rx_rd_ptr         <= 11'd0;
                        rx_frame_len      <= 11'd0;
                    end
                    default: ;
                endcase
            end

            // RX FIFO pop on read of RX_DATA
            if (sel && !we && (addr[4:2] == 3'd4) && rx_frame_ready) begin
                rx_rd_ptr <= rx_rd_ptr + 11'd1;
            end

            // TX FSM
            case (tx_state)
                TX_IDLE: begin
                    tx_en <= 1'b0;
                    txd   <= 8'd0;
                end
                TX_PRE: begin
                    tx_en <= 1'b1;
                    if (tx_cnt < 3'd7) begin
                        txd    <= 8'h55;
                        tx_cnt <= tx_cnt + 3'd1;
                    end else begin
                        txd        <= 8'hD5;
                        tx_cnt     <= 3'd0;
                        tx_rd_ptr  <= 11'd1; // pre-advance for next read
                        tx_wait_rd <= 1'b1;
                        tx_state   <= TX_DATA;
                    end
                end
                TX_DATA: begin
                    tx_en <= 1'b1;
                    if (tx_wait_rd) begin
                        // tx_mem_q holds byte 0 on first cycle
                        txd    <= tx_mem_q;
                        tx_crc <= tx_crc_next;
                        if (tx_len == 11'd1) begin
                            tx_state   <= TX_FCS;
                            tx_cnt     <= 3'd0;
                            tx_wait_rd <= 1'b0;
                        end else begin
                            tx_rd_ptr  <= tx_rd_ptr + 11'd1;
                            tx_len     <= tx_len - 11'd1;
                        end
                    end
                end
                TX_FCS: begin
                    tx_en <= 1'b1;
                    case (tx_cnt)
                        3'd0: txd <= ~tx_crc[7:0];
                        3'd1: txd <= ~tx_crc[15:8];
                        3'd2: txd <= ~tx_crc[23:16];
                        default: txd <= ~tx_crc[31:24];
                    endcase
                    if (tx_cnt == 3'd3) begin
                        tx_state  <= TX_IDLE;
                        tx_wr_ptr <= 11'd0;
                        tx_rd_ptr <= 11'd0;
                    end else begin
                        tx_cnt <= tx_cnt + 3'd1;
                    end
                end
            endcase

            // RX FSM
            if (ctrl_rx_en && !rx_frame_ready) begin
                if (eff_rx_dv) begin
                    if (!rx_in_frame) begin
                        rx_in_frame <= 1'b1;
                        rx_sfd_seen <= 1'b0;
                        rx_pre_ok   <= 3'd0;
                        rx_wr_ptr   <= 11'd0;
                        rx_crc      <= 32'hFFFF_FFFF;
                        if (eff_rxd == 8'h55) rx_pre_ok <= 3'd1;
                    end else if (!rx_sfd_seen) begin
                        if (eff_rxd == 8'h55) begin
                            if (rx_pre_ok < 3'd7) rx_pre_ok <= rx_pre_ok + 3'd1;
                        end else if (eff_rxd == 8'hD5 && rx_pre_ok >= 3'd1) begin
                            rx_sfd_seen <= 1'b1;
                        end else begin
                            rx_pre_ok <= 3'd0;
                        end
                    end else begin
                        rx_buf[rx_wr_ptr] <= eff_rxd;
                        rx_wr_ptr <= rx_wr_ptr + 11'd1;
                        rx_crc    <= rx_crc_next;
                    end
                end else if (rx_in_frame) begin
                    rx_in_frame <= 1'b0;
                    if (rx_sfd_seen && rx_wr_ptr >= 11'd18) begin
                        // Standard IEEE 802.3 CRC-32 residue check
                        if (rx_crc == 32'hDEBB_20E3) begin
                            rx_frame_len   <= rx_wr_ptr - 11'd4;
                            rx_frame_ready <= 1'b1;
                            rx_rd_ptr      <= 11'd0;
                        end else begin
                            rx_crc_err_sticky <= 1'b1;
                        end
                    end
                    rx_sfd_seen <= 1'b0;
                end
            end
        end
    end

    always @(*) begin
        case (addr[4:2])
            3'd0:    rdata = {29'd0, ctrl_loopback, ctrl_rx_en, ctrl_tx_en};
            3'd1:    rdata = {29'd0, rx_crc_err_sticky, rx_frame_ready, tx_busy};
            3'd4:    rdata = {24'd0, rx_mem_q};
            3'd5:    rdata = {21'd0, rx_frame_len};
            default: rdata = 32'd0;
        endcase
    end

endmodule
