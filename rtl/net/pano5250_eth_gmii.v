// SPDX-License-Identifier: MIT
// Pano5250 — Clean-room dual-clock GMII (1000M) / MII (100M/10M) Ethernet MAC
//
// Features:
//   - Register-compatible with pano5250_eth_mac.v at +0x00..+0x14
//   - ETH_CTRL[3] = mii_mode (0: 8-bit GMII, 1: 4-bit MII nibble mode)
//   - Integrated IEEE 802.3 Clause-22 MDIO master at +0x20/+0x24
//   - True dual-port 2 KB TX/RX BRAMs with 2-FF toggle CDC
//   - Auto-pads short TX frames (<60 bytes) to 60 bytes before 4-byte FCS
//   - 12-byte IFG after TX frame
//   - Drops RX frames with bad CRC-32 (residue 32'hDEBB_20E3) or len < 64B
//
// Register map (word-aligned, byte offsets from ETH_BASE):
//   +0x00 CTRL      [0]=tx_en, [1]=rx_en, [2]=loopback, [3]=mii_mode
//   +0x04 STATUS    [0]=tx_busy, [1]=rx_frame_ready, [2]=rx_crc_err_sticky
//   +0x08 TX_DATA   [7:0] Write appends byte to TX BRAM
//   +0x0C TX_CTRL   [0]=start_tx (W1S), [1]=clear_tx (W1S)
//   +0x10 RX_DATA   [7:0] Read pops next byte from RX BRAM
//   +0x14 RX_LEN    [11:0] Read latched length (excl. 4B FCS); Write clears ready/err
//   +0x20 MDIO_CMD  [31]=start, [26]=write, [25:21]=phy, [20:16]=reg, [15:0]=wdata
//   +0x24 MDIO_STAT [31]=busy, [15:0]=rdata

module pano5250_eth_gmii #(
    parameter [7:0] MDIO_CLK_DIV = 8'd20
) (
    input  wire        clk,
    input  wire        rst,

    // MMIO bus (sys_clk domain)
    input  wire        sel,
    input  wire [5:0]  addr,
    input  wire        we,
    input  wire [31:0] wdata,
    output reg  [31:0] rdata,

    // GMII/MII clock domains
    input  wire        eth_tx_clk,
    input  wire        eth_rx_clk,
    output wire        mii_mode,

    // PHY GMII/MII interface
    output reg         tx_en,
    output reg  [7:0]  txd,
    input  wire        rx_dv,
    input  wire [7:0]  rxd,

    // Clause-22 MDIO interface
    output wire        mdc,
    output wire        mdio_o,
    output wire        mdio_oe,
    input  wire        mdio_i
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

    // ------------------------------------------------------------------
    // 1. sys_clk Control / Status & MDIO
    // ------------------------------------------------------------------
    reg        ctrl_tx_en;
    reg        ctrl_rx_en;
    reg        ctrl_loopback;
    reg        ctrl_mii_mode;
    assign mii_mode = ctrl_mii_mode;

    reg [10:0] tx_wr_ptr;
    reg [10:0] tx_len_lat;
    reg        tx_busy_sys;
    reg        tx_req_tog_sys;

    reg [10:0] rx_rd_ptr;
    reg [10:0] rx_frame_len_sys;
    reg        rx_frame_ready;
    reg        rx_crc_err_sticky;
    reg        rx_ack_tog_sys;

    // Cross-domain done/err toggle signals from TX/RX clocks
    reg        tx_done_tog_tx;
    reg        rx_done_tog_rx;
    reg        rx_err_tog_rx;
    reg [10:0] rx_frame_len_rx;

    // Synchronizers into sys_clk
    reg [2:0]  tx_done_sync;
    reg [2:0]  rx_done_sync;
    reg [2:0]  rx_err_sync;

    // MDIO signals
    reg        mdio_start;
    reg        mdio_is_write;
    reg [4:0]  mdio_phy;
    reg [4:0]  mdio_reg;
    reg [15:0] mdio_wdata;
    wire       mdio_busy;
    wire [15:0] mdio_rdata;

    pano5250_mdio #(
        .CLK_DIV (MDIO_CLK_DIV)
    ) u_mdio (
        .clk      (clk),
        .rst      (rst),
        .start    (mdio_start),
        .is_write (mdio_is_write),
        .phy_addr (mdio_phy),
        .reg_addr (mdio_reg),
        .wdata    (mdio_wdata),
        .busy     (mdio_busy),
        .rdata    (mdio_rdata),
        .mdc      (mdc),
        .mdio_o   (mdio_o),
        .mdio_oe  (mdio_oe),
        .mdio_i   (mdio_i)
    );

    // Dual-port 2 KB BRAMs (no reset on memory arrays for clean BRAM inference)
    reg [7:0] tx_buf [0:2047];
    reg [7:0] rx_buf [0:2047];

    reg [7:0] rx_mem_q;
    reg [7:0] tx_mem_q;

    wire [3:0] reg_word = addr[5:2];
    wire _unused_ok = |addr[1:0] | |wdata[30:27];

    always @(posedge clk) begin
        rx_mem_q <= rx_buf[rx_rd_ptr];
        if (sel && we && (reg_word == 4'd2) && !tx_busy_sys) begin
            tx_buf[tx_wr_ptr] <= wdata[7:0];
        end
    end

    always @(posedge clk) begin
        if (rst) begin
            ctrl_tx_en        <= 1'b1;
            ctrl_rx_en        <= 1'b1;
            ctrl_loopback     <= 1'b0;
            ctrl_mii_mode     <= 1'b0;
            tx_wr_ptr         <= 11'd0;
            tx_len_lat        <= 11'd0;
            tx_busy_sys       <= 1'b0;
            tx_req_tog_sys    <= 1'b0;
            rx_rd_ptr         <= 11'd0;
            rx_frame_len_sys  <= 11'd0;
            rx_frame_ready    <= 1'b0;
            rx_crc_err_sticky <= 1'b0;
            rx_ack_tog_sys    <= 1'b0;
            tx_done_sync      <= 3'd0;
            rx_done_sync      <= 3'd0;
            rx_err_sync       <= 3'd0;
            mdio_start        <= 1'b0;
            mdio_is_write     <= 1'b0;
            mdio_phy          <= 5'd0;
            mdio_reg          <= 5'd0;
            mdio_wdata        <= 16'd0;
        end else begin
            mdio_start <= 1'b0;

            tx_done_sync <= {tx_done_sync[1:0], tx_done_tog_tx};
            rx_done_sync <= {rx_done_sync[1:0], rx_done_tog_rx};
            rx_err_sync  <= {rx_err_sync[1:0],  rx_err_tog_rx};

            if (tx_done_sync[2] != tx_done_sync[1]) begin
                tx_busy_sys <= 1'b0;
                tx_wr_ptr   <= 11'd0;
            end

            if (rx_done_sync[2] != rx_done_sync[1]) begin
                rx_frame_ready   <= 1'b1;
                rx_frame_len_sys <= rx_frame_len_rx;
                rx_rd_ptr        <= 11'd0;
            end

            if (rx_err_sync[2] != rx_err_sync[1]) begin
                rx_crc_err_sticky <= 1'b1;
            end

            if (sel && we) begin
                case (reg_word)
                    4'd0: begin
                        ctrl_tx_en    <= wdata[0];
                        ctrl_rx_en    <= wdata[1];
                        ctrl_loopback <= wdata[2];
                        ctrl_mii_mode <= wdata[3];
                    end
                    4'd2: begin
                        if (!tx_busy_sys) begin
                            tx_wr_ptr <= tx_wr_ptr + 11'd1;
                        end
                    end
                    4'd3: begin
                        if (wdata[1]) begin
                            tx_wr_ptr <= 11'd0;
                        end else if (wdata[0] && !tx_busy_sys && ctrl_tx_en && (tx_wr_ptr != 11'd0)) begin
                            tx_len_lat     <= tx_wr_ptr;
                            tx_busy_sys    <= 1'b1;
                            tx_req_tog_sys <= ~tx_req_tog_sys;
                        end
                    end
                    4'd5: begin
                        if (rx_frame_ready) begin
                            rx_ack_tog_sys <= ~rx_ack_tog_sys;
                        end
                        rx_frame_ready    <= 1'b0;
                        rx_crc_err_sticky <= 1'b0;
                        rx_rd_ptr         <= 11'd0;
                        rx_frame_len_sys  <= 11'd0;
                    end
                    4'd8: begin // +0x20 MDIO_CMD
                        if (wdata[31] && !mdio_busy) begin
                            mdio_start    <= 1'b1;
                            mdio_is_write <= wdata[26];
                            mdio_phy      <= wdata[25:21];
                            mdio_reg      <= wdata[20:16];
                            mdio_wdata    <= wdata[15:0];
                        end
                    end
                    default: ;
                endcase
            end

            if (sel && !we && (reg_word == 4'd4) && rx_frame_ready) begin
                rx_rd_ptr <= rx_rd_ptr + 11'd1;
            end
        end
    end

    always @(*) begin
        case (reg_word)
            4'd0:    rdata = {28'd0, ctrl_mii_mode, ctrl_loopback, ctrl_rx_en, ctrl_tx_en};
            4'd1:    rdata = {29'd0, rx_crc_err_sticky, rx_frame_ready, tx_busy_sys};
            4'd4:    rdata = {24'd0, rx_mem_q};
            4'd5:    rdata = {21'd0, rx_frame_len_sys};
            4'd9:    rdata = {mdio_busy, 15'd0, mdio_rdata}; // +0x24 MDIO_STAT
            default: rdata = 32'd0;
        endcase
    end

    // ------------------------------------------------------------------
    // 2. TX FSM (eth_tx_clk domain)
    // ------------------------------------------------------------------
    localparam [2:0] TX_IDLE = 3'd0;
    localparam [2:0] TX_PRE  = 3'd1;
    localparam [2:0] TX_DATA = 3'd2;
    localparam [2:0] TX_PAD  = 3'd3;
    localparam [2:0] TX_FCS  = 3'd4;
    localparam [2:0] TX_IFG  = 3'd5;

    reg [2:0]  tx_state;
    reg [1:0]  tx_req_sync;
    reg        tx_req_seen;
    reg [1:0]  tx_mii_sync;
    reg [1:0]  tx_rst_sync;
    reg [10:0] tx_rd_ptr;
    reg [10:0] tx_bytes_left;
    reg [10:0] tx_sent_cnt;
    reg [3:0]  tx_cnt;
    reg        tx_nib_hi;
    reg [7:0]  tx_cur_byte;
    reg [31:0] tx_crc;

    wire tx_rst    = tx_rst_sync[1];
    wire tx_mii    = tx_mii_sync[1];
    wire [7:0] tx_fcs_b = (tx_cnt[1:0] == 2'd0) ? ~tx_crc[7:0]   :
                          (tx_cnt[1:0] == 2'd1) ? ~tx_crc[15:8]  :
                          (tx_cnt[1:0] == 2'd2) ? ~tx_crc[23:16] :
                                                  ~tx_crc[31:24];
    wire [31:0] tx_crc_data_next = crc32_byte(tx_crc, tx_mii ? tx_cur_byte : tx_mem_q);
    wire [31:0] tx_crc_pad_next  = crc32_byte(tx_crc, 8'h00);

    always @(posedge eth_tx_clk) begin
        tx_mem_q <= tx_buf[tx_rd_ptr];
    end

    always @(posedge eth_tx_clk) begin
        if (rst) begin
            tx_rst_sync <= 2'b11;
        end else begin
            tx_rst_sync <= {tx_rst_sync[0], 1'b0};
        end
    end

    always @(posedge eth_tx_clk) begin
        if (tx_rst) begin
            tx_state       <= TX_IDLE;
            tx_req_sync    <= 2'd0;
            tx_req_seen    <= 1'b0;
            tx_mii_sync    <= 2'd0;
            tx_done_tog_tx <= 1'b0;
            tx_rd_ptr      <= 11'd0;
            tx_bytes_left  <= 11'd0;
            tx_sent_cnt    <= 11'd0;
            tx_cnt         <= 4'd0;
            tx_nib_hi      <= 1'b0;
            tx_cur_byte    <= 8'd0;
            tx_crc         <= 32'hFFFF_FFFF;
            tx_en          <= 1'b0;
            txd            <= 8'd0;
        end else begin
            tx_req_sync <= {tx_req_sync[0], tx_req_tog_sys};
            tx_mii_sync <= {tx_mii_sync[0], ctrl_mii_mode};

            case (tx_state)
                TX_IDLE: begin
                    tx_en     <= 1'b0;
                    txd       <= 8'd0;
                    tx_nib_hi <= 1'b0;
                    tx_rd_ptr <= 11'd0;
                    if (tx_req_sync[1] != tx_req_seen) begin
                        tx_req_seen   <= tx_req_sync[1];
                        tx_bytes_left <= tx_len_lat;
                        tx_sent_cnt   <= 11'd0;
                        tx_cnt        <= 4'd0;
                        tx_crc        <= 32'hFFFF_FFFF;
                        tx_state      <= TX_PRE;
                    end
                end

                TX_PRE: begin
                    tx_en <= 1'b1;
                    if (!tx_mii) begin
                        if (tx_cnt < 4'd7) begin
                            txd    <= 8'h55;
                            tx_cnt <= tx_cnt + 4'd1;
                        end else begin
                            txd       <= 8'hD5;
                            tx_cnt    <= 4'd0;
                            tx_rd_ptr <= 11'd1;
                            tx_state  <= TX_DATA;
                        end
                    end else begin
                        if (!tx_nib_hi) begin
                            txd       <= 8'h05;
                            tx_nib_hi <= 1'b1;
                        end else begin
                            tx_nib_hi <= 1'b0;
                            if (tx_cnt < 4'd7) begin
                                txd    <= 8'h05;
                                tx_cnt <= tx_cnt + 4'd1;
                            end else begin
                                txd       <= 8'h0D;
                                tx_cnt    <= 4'd0;
                                tx_rd_ptr <= 11'd0;
                                tx_state  <= TX_DATA;
                            end
                        end
                    end
                end

                TX_DATA: begin
                    tx_en <= 1'b1;
                    if (!tx_mii) begin
                        txd         <= tx_mem_q;
                        tx_crc      <= tx_crc_data_next;
                        tx_sent_cnt <= tx_sent_cnt + 11'd1;
                        if (tx_bytes_left == 11'd1) begin
                            tx_cnt <= 4'd0;
                            if (tx_sent_cnt + 11'd1 < 11'd60) begin
                                tx_state <= TX_PAD;
                            end else begin
                                tx_state <= TX_FCS;
                            end
                        end else begin
                            tx_bytes_left <= tx_bytes_left - 11'd1;
                            tx_rd_ptr     <= tx_rd_ptr + 11'd1;
                        end
                    end else begin
                        if (!tx_nib_hi) begin
                            tx_cur_byte <= tx_mem_q;
                            txd         <= {4'd0, tx_mem_q[3:0]};
                            tx_rd_ptr   <= tx_rd_ptr + 11'd1;
                            tx_nib_hi   <= 1'b1;
                        end else begin
                            txd         <= {4'd0, tx_cur_byte[7:4]};
                            tx_nib_hi   <= 1'b0;
                            tx_crc      <= tx_crc_data_next;
                            tx_sent_cnt <= tx_sent_cnt + 11'd1;
                            if (tx_bytes_left == 11'd1) begin
                                tx_cnt <= 4'd0;
                                if (tx_sent_cnt + 11'd1 < 11'd60) begin
                                    tx_state <= TX_PAD;
                                end else begin
                                    tx_state <= TX_FCS;
                                end
                            end else begin
                                tx_bytes_left <= tx_bytes_left - 11'd1;
                            end
                        end
                    end
                end

                TX_PAD: begin
                    tx_en <= 1'b1;
                    if (!tx_mii) begin
                        txd         <= 8'h00;
                        tx_crc      <= tx_crc_pad_next;
                        tx_sent_cnt <= tx_sent_cnt + 11'd1;
                        if (tx_sent_cnt + 11'd1 >= 11'd60) begin
                            tx_cnt   <= 4'd0;
                            tx_state <= TX_FCS;
                        end
                    end else begin
                        if (!tx_nib_hi) begin
                            txd       <= 8'h00;
                            tx_nib_hi <= 1'b1;
                        end else begin
                            txd         <= 8'h00;
                            tx_nib_hi   <= 1'b0;
                            tx_crc      <= tx_crc_pad_next;
                            tx_sent_cnt <= tx_sent_cnt + 11'd1;
                            if (tx_sent_cnt + 11'd1 >= 11'd60) begin
                                tx_cnt   <= 4'd0;
                                tx_state <= TX_FCS;
                            end
                        end
                    end
                end

                TX_FCS: begin
                    tx_en <= 1'b1;
                    if (!tx_mii) begin
                        txd <= tx_fcs_b;
                        if (tx_cnt == 4'd3) begin
                            tx_cnt   <= 4'd0;
                            tx_state <= TX_IFG;
                        end else begin
                            tx_cnt <= tx_cnt + 4'd1;
                        end
                    end else begin
                        if (!tx_nib_hi) begin
                            txd       <= {4'd0, tx_fcs_b[3:0]};
                            tx_nib_hi <= 1'b1;
                        end else begin
                            txd       <= {4'd0, tx_fcs_b[7:4]};
                            tx_nib_hi <= 1'b0;
                            if (tx_cnt == 4'd3) begin
                                tx_cnt   <= 4'd0;
                                tx_state <= TX_IFG;
                            end else begin
                                tx_cnt <= tx_cnt + 4'd1;
                            end
                        end
                    end
                end

                TX_IFG: begin
                    tx_en <= 1'b0;
                    txd   <= 8'd0;
                    if (tx_cnt == 4'd11) begin
                        tx_cnt         <= 4'd0;
                        tx_done_tog_tx <= ~tx_done_tog_tx;
                        tx_state       <= TX_IDLE;
                    end else begin
                        tx_cnt <= tx_cnt + 4'd1;
                    end
                end

                default: tx_state <= TX_IDLE;
            endcase
        end
    end

    // ------------------------------------------------------------------
    // 3. RX FSM (eth_rx_clk domain)
    // ------------------------------------------------------------------
    reg [1:0]  rx_rst_sync;
    reg [1:0]  rx_en_sync;
    reg [1:0]  rx_mii_sync;
    reg [1:0]  rx_lb_sync;
    reg [1:0]  rx_ack_sync;
    reg        rx_ack_seen;
    reg        rx_buf_full_rx;

    reg        rx_in_frame;
    reg        rx_sfd_seen;
    reg [2:0]  rx_pre_ok;
    reg        rx_nib_hi;
    reg [3:0]  rx_nib_lo;
    reg [10:0] rx_wr_ptr;
    reg [31:0] rx_crc;

    wire rx_rst  = rx_rst_sync[1];
    wire rx_en   = rx_en_sync[1];
    wire rx_mii  = rx_mii_sync[1];
    wire rx_lb   = rx_lb_sync[1];

    (* IOB = "TRUE" *) reg       rx_dv_in;
    (* IOB = "TRUE" *) reg [7:0] rxd_in;
    reg       rx_dv_q;
    reg [7:0] rxd_q;
    always @(posedge eth_rx_clk) begin
        rx_dv_in <= rx_dv;
        rxd_in   <= rxd;
        rx_dv_q  <= rx_dv_in;
        rxd_q    <= rxd_in;
    end

    wire       eff_rx_dv = rx_lb ? tx_en : rx_dv_q;
    wire [7:0] eff_rxd   = rx_lb ? txd   : rxd_q;

    wire [7:0]  rx_byte_in = rx_mii ? {eff_rxd[3:0], rx_nib_lo} : eff_rxd;
    wire        rx_byte_we = rx_in_frame && rx_sfd_seen && eff_rx_dv && (!rx_mii || rx_nib_hi)
                           && !rx_buf_full_rx && (rx_wr_ptr < 11'd2047);
    wire [31:0] rx_crc_next = crc32_byte(rx_crc, rx_byte_in);

    always @(posedge eth_rx_clk) begin
        if (rx_byte_we) begin
            rx_buf[rx_wr_ptr] <= rx_byte_in;
        end
    end

    always @(posedge eth_rx_clk) begin
        if (rst) begin
            rx_rst_sync <= 2'b11;
        end else begin
            rx_rst_sync <= {rx_rst_sync[0], 1'b0};
        end
    end

    always @(posedge eth_rx_clk) begin
        if (rx_rst) begin
            rx_en_sync      <= 2'd0;
            rx_mii_sync     <= 2'd0;
            rx_lb_sync      <= 2'd0;
            rx_ack_sync     <= 2'd0;
            rx_ack_seen     <= 1'b0;
            rx_buf_full_rx  <= 1'b0;
            rx_done_tog_rx  <= 1'b0;
            rx_err_tog_rx   <= 1'b0;
            rx_frame_len_rx <= 11'd0;
            rx_in_frame     <= 1'b0;
            rx_sfd_seen     <= 1'b0;
            rx_pre_ok       <= 3'd0;
            rx_nib_hi       <= 1'b0;
            rx_nib_lo       <= 4'd0;
            rx_wr_ptr       <= 11'd0;
            rx_crc          <= 32'hFFFF_FFFF;
        end else begin
            rx_en_sync  <= {rx_en_sync[0],  ctrl_rx_en};
            rx_mii_sync <= {rx_mii_sync[0], ctrl_mii_mode};
            rx_lb_sync  <= {rx_lb_sync[0],  ctrl_loopback};
            rx_ack_sync <= {rx_ack_sync[0], rx_ack_tog_sys};

            if (rx_ack_sync[1] != rx_ack_seen) begin
                rx_ack_seen    <= rx_ack_sync[1];
                rx_buf_full_rx <= 1'b0;
            end

            if (eff_rx_dv) begin
                if (!rx_in_frame) begin
                    rx_in_frame <= 1'b1;
                    rx_sfd_seen <= 1'b0;
                    rx_pre_ok   <= 3'd0;
                    rx_nib_hi   <= 1'b0;
                    rx_wr_ptr   <= 11'd0;
                    rx_crc      <= 32'hFFFF_FFFF;
                    if (!rx_mii && eff_rxd == 8'h55) rx_pre_ok <= 3'd1;
                    if (rx_mii && eff_rxd[3:0] == 4'h5) rx_pre_ok <= 3'd1;
                end else if (!rx_sfd_seen) begin
                    if (!rx_mii) begin
                        if (eff_rxd == 8'h55) begin
                            if (rx_pre_ok < 3'd7) rx_pre_ok <= rx_pre_ok + 3'd1;
                        end else if (eff_rxd == 8'hD5 && rx_pre_ok >= 3'd1) begin
                            rx_sfd_seen <= 1'b1;
                        end else begin
                            rx_pre_ok <= 3'd0;
                        end
                    end else begin
                        if (eff_rxd[3:0] == 4'h5) begin
                            if (rx_pre_ok < 3'd7) rx_pre_ok <= rx_pre_ok + 3'd1;
                        end else if (eff_rxd[3:0] == 4'hD && rx_pre_ok >= 3'd1) begin
                            rx_sfd_seen <= 1'b1;
                            rx_nib_hi   <= 1'b0;
                        end else begin
                            rx_pre_ok <= 3'd0;
                        end
                    end
                end else if (rx_en && !rx_buf_full_rx) begin
                    if (!rx_mii) begin
                        rx_wr_ptr <= rx_wr_ptr + 11'd1;
                        rx_crc    <= rx_crc_next;
                    end else if (!rx_nib_hi) begin
                        rx_nib_lo <= eff_rxd[3:0];
                        rx_nib_hi <= 1'b1;
                    end else begin
                        rx_nib_hi <= 1'b0;
                        rx_wr_ptr <= rx_wr_ptr + 11'd1;
                        rx_crc    <= rx_crc_next;
                    end
                end
            end else if (rx_in_frame) begin
                rx_in_frame <= 1'b0;
                if (rx_en && rx_sfd_seen && !rx_buf_full_rx && rx_wr_ptr >= 11'd18) begin
                    if (rx_wr_ptr >= 11'd64 && rx_crc == 32'hDEBB_20E3) begin
                        rx_frame_len_rx <= rx_wr_ptr - 11'd4;
                        rx_buf_full_rx  <= 1'b1;
                        rx_done_tog_rx  <= ~rx_done_tog_rx;
                    end else if (rx_crc != 32'hDEBB_20E3) begin
                        rx_err_tog_rx <= ~rx_err_tog_rx;
                    end
                end
                rx_sfd_seen <= 1'b0;
                rx_nib_hi   <= 1'b0;
            end
        end
    end

endmodule
