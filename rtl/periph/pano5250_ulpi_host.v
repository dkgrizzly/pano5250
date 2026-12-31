// SPDX-License-Identifier: MIT
// Pano5250 — Clean-room SMSC USB3300 ULPI 1.1 Host Controller (FS/LS)
//
// Dual-clock: sys_clk (50 MHz MMIO) <-> ulpi_clk (60 MHz PHY) with 2-FF toggle CDC.
// Features:
//   - ULPI register read/write (6-bit address space)
//   - Hardware 1 ms SOF generator with EOF2 guard
//   - Atomic SETUP / OUT / IN transfers with USB CRC-5 and CRC-16 generation/check
//   - Low-Speed PRE mode compatibility (controlled via USB3300 FuncCtrl register)
//   - Continuous RXCMD monitoring (linestate, Vbus, host disconnect)
//
// Register map (byte offsets from USB_BASE = 0x2000_6000):
//   +0x00 USB_CTRL     [0]=phy_rst (HI, def 0), [1]=hub_rst_n (LO, def 0),
//                      [2]=sof_en, [3]=tx_clear (W1S)
//   +0x04 USB_STATUS   [0]=xfer_busy, [1]=reg_busy, [3:2]=xfer_res (0=ACK,1=NAK,2=STALL,3=ERR),
//                      [4]=rx_crc_err, [5]=ulpi_pll_locked, [15:8]=last_rxcmd, [26:16]=frame_num
//   +0x08 USB_REG_CMD  W: {start[31], is_write[24], reg_addr[21:16], wdata[7:0]}
//                      R: {reg_busy[31], 23'd0, rdata[7:0]}
//   +0x0C USB_XFER_CMD W: {start[31], ls[28], tok_pid[27:24], data_pid[23:20],
//                          ep[19:16], dev_addr[14:8], tx_len[6:0]}
//   +0x10 USB_TX_DATA  W: [7:0] append byte to 64-byte TX buffer
//   +0x14 USB_RX_DATA  R: [7:0] pop byte from 64-byte RX buffer
//   +0x18 USB_RX_LEN   R: [6:0] latched RX payload length (excl. 2B CRC-16)
//   +0x1C USB_DBG      R: [7:0]=ulpi_hb, [12:8]=st, [13]=dir, [14]=nxt, [15]=pll_locked

module pano5250_ulpi_host #(
    parameter [15:0] SOF_PERIOD = 16'd60000, // 1.000 ms @ 60 MHz
    parameter [15:0] EOF2_GUARD = 16'd54000  // hold new xfers during last 100 us before SOF
) (
    input  wire        clk,
    input  wire        rst,

    // MMIO bus (sys_clk domain)
    input  wire        sel,
    input  wire [5:0]  addr,
    input  wire        we,
    input  wire [31:0] wdata,
    output reg  [31:0] rdata,

    // Reset & PLL sideband
    output reg         usb_phy_rst,      // active HIGH to USB3300 pin 9
    output reg         uhub_reset_n,     // active LOW to USB2514 hub
    input  wire        ulpi_pll_locked,

    // ULPI 1.1 bus (60 MHz ulpi_clk domain)
    input  wire        ulpi_clk,
    input  wire        ulpi_dir,
    input  wire        ulpi_nxt,
    output reg         ulpi_stp,
    output reg  [7:0]  ulpi_data_o,
    input  wire [7:0]  ulpi_data_i,
    output wire        ulpi_data_t       // 1 = hi-Z (PHY drives), 0 = FPGA drives
);

    // Always yield bus when PHY asserts DIR and during PHY->Link turnaround cycle
    reg u_dir_d;
    assign ulpi_data_t = ulpi_dir || u_dir_d;

    // USB 2.0 CRC-5 (G(x) = x^5 + x^2 + 1, reflected 0x14, init 0x1F, final invert)
    function [4:0] usb_crc5;
        input [10:0] data;
        integer i;
        reg [4:0] c;
        reg       fb;
        begin
            c = 5'h1F;
            for (i = 0; i < 11; i = i + 1) begin
                fb = data[i] ^ c[0];
                c  = {1'b0, c[4:1]};
                if (fb) c = c ^ 5'h14;
            end
            usb_crc5 = ~c;
        end
    endfunction

    // USB 2.0 CRC-16 byte update (G(x) = x^16 + x^15 + x^2 + 1, reflected 0xA001)
    function [15:0] usb_crc16_byte;
        input [15:0] crc_in;
        input [7:0]  d;
        integer i;
        reg [15:0] c;
        begin
            c = crc_in ^ {8'd0, d};
            for (i = 0; i < 8; i = i + 1) begin
                if (c[0])
                    c = (c >> 1) ^ 16'hA001;
                else
                    c = c >> 1;
            end
            usb_crc16_byte = c;
        end
    endfunction

    // ------------------------------------------------------------------
    // 1. sys_clk MMIO registers and CDC launch
    // ------------------------------------------------------------------
    reg        ctrl_sof_en;
    reg [5:0]  tx_wr_ptr;
    reg [5:0]  rx_rd_ptr;

    // 64-byte TX & RX staging buffers (written in one clock, stable during handshake)
    reg [7:0]  tx_buf [0:63];
    reg [7:0]  rx_buf [0:63];

    // Latched register command (sys -> ulpi)
    reg        reg_req_tog;
    reg        reg_busy_sys;
    reg        reg_is_wr_lat;
    reg [5:0]  reg_addr_lat;
    reg [7:0]  reg_wdata_lat;
    reg [7:0]  reg_rdata_sys;

    // Latched transfer command (sys -> ulpi)
    reg        xfer_req_tog;
    reg        xfer_busy_sys;
    reg        xfer_ls_lat;
    reg [3:0]  xfer_tok_pid_lat;
    reg [3:0]  xfer_data_pid_lat;
    reg [3:0]  xfer_ep_lat;
    reg [6:0]  xfer_addr_lat;
    reg [6:0]  xfer_txlen_lat;
    reg [1:0]  xfer_res_sys;
    reg        xfer_crc_err_sys;
    reg [6:0]  rx_len_sys;
    reg [11:0] ipg_fs_sys;

    // Status mirrored from ulpi_clk
    reg        reg_done_tog_u;
    reg [7:0]  reg_rdata_u;
    reg        xfer_done_tog_u;
    reg [1:0]  xfer_res_u;
    reg        xfer_crc_err_u;
    reg [6:0]  rx_len_u;
    reg [7:0]  last_rxcmd_u;
    reg [10:0] frame_num_u;
    reg [7:0]  u_hb_cnt;
    reg [15:0] u_wdog;
    reg [7:0]  last_rx_pid_u;
    reg [3:0]  xfer_cnt_u;
    reg [3:0]  last_rx_idx_u;
    reg [7:0]  tok_cyc_u;
    reg [9:0]  dat_cyc_cnt_u;
    reg [7:0]  rx_ev_mask_u;
    reg [7:0]  wait_rxcmd_u;
    reg [15:0] ms_gate_cnt;
    reg        ms_gate_tog;
    reg [2:0]  u_ms_tog_sync;
    reg [15:0] uclk_cnt_u;
    reg [15:0] uclk_per_ms_u;
    reg [7:0]  ipg_se0_cyc_u;
    reg [7:0]  ipg_j_cyc_u;
    reg [7:0]  sof_cyc_u;
    reg [7:0]  sof_wdog_cnt_u;
    reg        ipg_se0_seen_u;

    // Synchronizers into sys_clk
    reg [2:0]  reg_done_sync;
    reg [2:0]  xfer_done_sync;
    reg [1:0]  pll_lock_sync;
    reg [7:0]  rxcmd_sync1, rxcmd_sync2;
    reg [10:0] fnum_sync1,  fnum_sync2;
    reg [14:0] dbg_sync1,   dbg_sync2;
    reg [15:0] dbg_hi_sync1, dbg_hi_sync2;
    reg [31:0] trace_sync1,  trace_sync2;
    reg [31:0] diag2_sync1,  diag2_sync2;
    reg [15:0] uclk_sync1,   uclk_sync2;

    wire [3:0] reg_word = addr[5:2];
    wire _unused_ok = |addr[1:0] | |wdata[30:29] | |wdata[23:22] | wdata[15] | |dat_cyc_cnt_u[1:0];

    always @(posedge clk) begin
        if (rst) begin
            usb_phy_rst      <= 1'b0; // keep USB3300 running so ulpi_clk starts at boot
            uhub_reset_n     <= 1'b0;
            ctrl_sof_en      <= 1'b0;
            tx_wr_ptr        <= 6'd0;
            rx_rd_ptr        <= 6'd0;
            reg_req_tog      <= 1'b0;
            reg_busy_sys     <= 1'b0;
            reg_is_wr_lat    <= 1'b0;
            reg_addr_lat     <= 6'd0;
            reg_wdata_lat    <= 8'd0;
            reg_rdata_sys    <= 8'd0;
            xfer_req_tog     <= 1'b0;
            xfer_busy_sys    <= 1'b0;
            xfer_ls_lat      <= 1'b0;
            xfer_tok_pid_lat <= 4'd0;
            xfer_data_pid_lat<= 4'd0;
            xfer_ep_lat      <= 4'd0;
            xfer_addr_lat    <= 7'd0;
            xfer_txlen_lat   <= 7'd0;
            xfer_res_sys     <= 2'd0;
            xfer_crc_err_sys <= 1'b0;
            rx_len_sys       <= 7'd0;
            ipg_fs_sys       <= 12'd190;
            reg_done_sync    <= 3'd0;
            xfer_done_sync   <= 3'd0;
            pll_lock_sync    <= 2'd0;
            rxcmd_sync1      <= 8'd0;
            rxcmd_sync2      <= 8'd0;
            fnum_sync1       <= 11'd0;
            fnum_sync2       <= 11'd0;
            dbg_sync1        <= 15'd0;
            dbg_sync2        <= 15'd0;
            dbg_hi_sync1     <= 16'd0;
            dbg_hi_sync2     <= 16'd0;
            trace_sync1      <= 32'd0;
            trace_sync2      <= 32'd0;
            ms_gate_cnt      <= 16'd0;
            ms_gate_tog      <= 1'b0;
            diag2_sync1      <= 32'd0;
            diag2_sync2      <= 32'd0;
            uclk_sync1       <= 16'd0;
            uclk_sync2       <= 16'd0;
        end else begin
            if (ms_gate_cnt == 16'd49999) begin
                ms_gate_cnt <= 16'd0;
                ms_gate_tog <= ~ms_gate_tog;
            end else begin
                ms_gate_cnt <= ms_gate_cnt + 16'd1;
            end
            reg_done_sync  <= {reg_done_sync[1:0],  reg_done_tog_u};
            xfer_done_sync <= {xfer_done_sync[1:0], xfer_done_tog_u};
            pll_lock_sync  <= {pll_lock_sync[0],    ulpi_pll_locked};
            rxcmd_sync1    <= last_rxcmd_u;
            rxcmd_sync2    <= rxcmd_sync1;
            fnum_sync1     <= frame_num_u;
            fnum_sync2     <= fnum_sync1;
            dbg_sync1      <= {ulpi_nxt, ulpi_dir, st, u_hb_cnt};
            dbg_sync2      <= dbg_sync1;
            dbg_hi_sync1   <= {last_rx_pid_u, xfer_cnt_u, last_rx_idx_u};
            dbg_hi_sync2   <= dbg_hi_sync1;
            trace_sync1    <= {dat_cyc_cnt_u[9:2], wait_rxcmd_u, rx_ev_mask_u, tok_cyc_u};
            trace_sync2    <= trace_sync1;
            diag2_sync1    <= {sof_wdog_cnt_u, sof_cyc_u, ipg_j_cyc_u, ipg_se0_cyc_u};
            diag2_sync2    <= diag2_sync1;
            uclk_sync1     <= uclk_per_ms_u;
            uclk_sync2     <= uclk_sync1;

            if (reg_done_sync[2] != reg_done_sync[1]) begin
                reg_busy_sys  <= 1'b0;
                reg_rdata_sys <= reg_rdata_u;
            end

            if (xfer_done_sync[2] != xfer_done_sync[1]) begin
                xfer_busy_sys    <= 1'b0;
                xfer_res_sys     <= xfer_res_u;
                xfer_crc_err_sys <= xfer_crc_err_u;
                rx_len_sys       <= rx_len_u;
                rx_rd_ptr        <= 6'd0;
                tx_wr_ptr        <= 6'd0;
            end

            if (sel && we) begin
                case (reg_word)
                    4'd0: begin // +0x00 USB_CTRL
                        usb_phy_rst  <= wdata[0];
                        uhub_reset_n <= wdata[1];
                        ctrl_sof_en  <= wdata[2];
                        if (wdata[3]) tx_wr_ptr <= 6'd0;
                    end
                    4'd2: begin // +0x08 USB_REG_CMD
                        if (wdata[31] && !reg_busy_sys && !xfer_busy_sys) begin
                            reg_is_wr_lat <= wdata[24];
                            reg_addr_lat  <= wdata[21:16];
                            reg_wdata_lat <= wdata[7:0];
                            reg_busy_sys  <= 1'b1;
                            reg_req_tog   <= ~reg_req_tog;
                        end
                    end
                    4'd3: begin // +0x0C USB_XFER_CMD
                        if (wdata[31] && !xfer_busy_sys && !reg_busy_sys) begin
                            xfer_ls_lat       <= wdata[28];
                            xfer_tok_pid_lat  <= wdata[27:24];
                            xfer_data_pid_lat <= wdata[23:20];
                            xfer_ep_lat       <= wdata[19:16];
                            xfer_addr_lat     <= wdata[14:8];
                            xfer_txlen_lat    <= wdata[6:0];
                            xfer_res_sys      <= 2'd3;
                            rx_len_sys        <= 7'd0;
                            xfer_busy_sys     <= 1'b1;
                            xfer_req_tog      <= ~xfer_req_tog;
                        end
                    end
                    4'd4: begin // +0x10 USB_TX_DATA
                        if (!xfer_busy_sys) begin
                            tx_buf[tx_wr_ptr] <= wdata[7:0];
                            tx_wr_ptr <= tx_wr_ptr + 6'd1;
                        end
                    end
                    4'd8: begin // +0x20 USB_IPG (FS inter-packet gap @ 60 MHz)
                        if (!xfer_busy_sys) begin
                            ipg_fs_sys <= wdata[11:0];
                        end
                    end
                    default: ;
                endcase
            end else if (sel && !we && (reg_word == 4'd5)) begin
                rx_rd_ptr <= rx_rd_ptr + 6'd1;
            end
        end
    end

    always @(*) begin
        case (reg_word)
            4'd0:    rdata = {29'd0, ctrl_sof_en, uhub_reset_n, usb_phy_rst};
            4'd1:    rdata = {5'd0, fnum_sync2, rxcmd_sync2, 2'd0,
                              pll_lock_sync[1], xfer_crc_err_sys,
                              xfer_res_sys, reg_busy_sys, xfer_busy_sys};
            4'd2:    rdata = {reg_busy_sys, 23'd0, reg_rdata_sys};
            4'd5:    rdata = {24'd0, rx_buf[rx_rd_ptr]};
            4'd6:    rdata = {25'd0, rx_len_sys};
            4'd7:    rdata = {dbg_hi_sync2, pll_lock_sync[1], dbg_sync2}; // +0x1C USB_DBG
            4'd8:    rdata = {20'd0, ipg_fs_sys};                         // +0x20 USB_IPG
            4'd9:    rdata = trace_sync2;                                 // +0x24 USB_TRACE
            4'd10:   rdata = diag2_sync2;                                 // +0x28 USB_DIAG2
            4'd11:   rdata = {16'd0, uclk_sync2};                         // +0x2C USB_UCLK (ulpi_clk kHz)
            default: rdata = 32'd0;
        endcase
    end

    // ------------------------------------------------------------------
    // 2. ULPI 1.1 State Machine (60 MHz ulpi_clk domain)
    // ------------------------------------------------------------------
    localparam [4:0]
        U_IDLE      = 5'd0,
        U_REGW_CMD  = 5'd1,
        U_REGW_DAT  = 5'd2,
        U_REGW_STP  = 5'd3,
        U_REGR_CMD  = 5'd4,
        U_REGR_WAIT = 5'd5,
        U_REGR_DAT  = 5'd6,
        U_SOF_CMD   = 5'd7,
        U_SOF_B0    = 5'd8,
        U_SOF_B1    = 5'd9,
        U_SOF_STP   = 5'd10,
        U_TOK_CMD   = 5'd11,
        U_TOK_B0    = 5'd12,
        U_TOK_B1    = 5'd13,
        U_TOK_STP   = 5'd14,
        U_IPG       = 5'd15,
        U_DAT_CMD   = 5'd16,
        U_DAT_PAY   = 5'd17,
        U_DAT_CRC0  = 5'd18,
        U_DAT_CRC1  = 5'd19,
        U_DAT_STP   = 5'd20,
        U_WAIT_RX   = 5'd21,
        U_RX_PKT    = 5'd22,
        U_ACK_CMD   = 5'd23,
        U_ACK_STP   = 5'd24,
        U_FINISH    = 5'd25,
        U_SOF_GAP   = 5'd26,
        U_ACK_GAP   = 5'd27,
        U_ACK_POST  = 5'd28;

    reg [4:0]  st;
    reg [1:0]  u_rst_sync;
    reg [1:0]  u_sof_en_sync;
    reg [1:0]  u_reg_req_sync;
    reg        u_reg_req_seen;
    reg [1:0]  u_xfer_req_sync;
    reg        u_xfer_req_seen;

    reg [15:0] sof_cnt;
    reg        sof_pending;
    reg [15:0] wait_cnt;
    reg [10:0] tok11;
    wire [4:0] tok_crc5 = usb_crc5(tok11);

    reg [6:0]  tx_idx;
    reg [15:0] tx_crc16;
    reg [7:0]  rx_pid;
    reg [6:0]  rx_idx;
    reg [15:0] rx_crc16;
    reg        is_in_xfer;
    reg        rx_got_pkt;

    wire u_rst         = u_rst_sync[1];
    wire u_sof_en      = u_sof_en_sync[1];
    wire ulpi_bus_idle = !ulpi_dir && !u_dir_d;
    wire ulpi_tx_adv   = ulpi_bus_idle && ulpi_nxt;
    wire [15:0] rx_timeout_max = xfer_ls_lat ? 16'd8000 : 16'd4000;
    wire [15:0] tx_crc16_next  = usb_crc16_byte(tx_crc16, tx_buf[tx_idx[5:0]]);
    wire [15:0] rx_crc16_next  = usb_crc16_byte(rx_crc16, ulpi_data_i);
    wire        rx_in_data     = (st == U_RX_PKT) && ulpi_dir && ulpi_nxt;
    wire        dir_rise       = ulpi_dir && !u_dir_d;

    always @(posedge ulpi_clk) begin
        if (rst)
            u_rst_sync <= 2'b11;
        else
            u_rst_sync <= {u_rst_sync[0], 1'b0};
    end

    always @(posedge ulpi_clk) begin
        if (u_rst) begin
            st              <= U_IDLE;
            u_sof_en_sync   <= 2'd0;
            u_reg_req_sync  <= 2'd0;
            u_reg_req_seen  <= 1'b0;
            u_xfer_req_sync <= 2'd0;
            u_xfer_req_seen <= 1'b0;
            u_dir_d         <= 1'b0;
            sof_cnt         <= 16'd0;
            sof_pending     <= 1'b0;
            frame_num_u     <= 11'd0;
            wait_cnt        <= 16'd0;
            tok11           <= 11'd0;
            tx_idx          <= 7'd0;
            tx_crc16        <= 16'hFFFF;
            rx_pid          <= 8'd0;
            rx_idx          <= 7'd0;
            rx_crc16        <= 16'hFFFF;
            is_in_xfer      <= 1'b0;
            rx_got_pkt      <= 1'b0;
            ulpi_stp        <= 1'b0;
            ulpi_data_o     <= 8'd0;
            reg_done_tog_u  <= 1'b0;
            reg_rdata_u     <= 8'd0;
            xfer_done_tog_u <= 1'b0;
            xfer_res_u      <= 2'd0;
            xfer_crc_err_u  <= 1'b0;
            rx_len_u        <= 7'd0;
            last_rxcmd_u    <= 8'd0;
            u_hb_cnt        <= 8'd0;
            u_wdog          <= 16'd0;
            last_rx_pid_u   <= 8'd0;
            xfer_cnt_u      <= 4'd0;
            last_rx_idx_u   <= 4'd0;
            tok_cyc_u       <= 8'd0;
            dat_cyc_cnt_u   <= 10'd0;
            rx_ev_mask_u    <= 8'd0;
            wait_rxcmd_u    <= 8'd0;
            u_ms_tog_sync   <= 3'd0;
            uclk_cnt_u      <= 16'd0;
            uclk_per_ms_u   <= 16'd0;
            ipg_se0_cyc_u   <= 8'd0;
            ipg_j_cyc_u     <= 8'd0;
            sof_cyc_u       <= 8'd0;
            sof_wdog_cnt_u  <= 8'd0;
            ipg_se0_seen_u  <= 1'b0;
        end else begin
            u_hb_cnt        <= u_hb_cnt + 8'd1;
            u_ms_tog_sync   <= {u_ms_tog_sync[1:0], ms_gate_tog};
            if (u_ms_tog_sync[2] != u_ms_tog_sync[1]) begin
                uclk_per_ms_u <= uclk_cnt_u;
                uclk_cnt_u    <= 16'd1;
            end else if (uclk_cnt_u != 16'hFFFF) begin
                uclk_cnt_u <= uclk_cnt_u + 16'd1;
            end
            u_sof_en_sync   <= {u_sof_en_sync[0],   ctrl_sof_en};
            u_reg_req_sync  <= {u_reg_req_sync[0],  reg_req_tog};
            u_xfer_req_sync <= {u_xfer_req_sync[0], xfer_req_tog};
            u_dir_d         <= ulpi_dir;

            // Continuously monitor ULPI RXCMD whenever PHY drives DIR=1, NXT=0
            if (ulpi_dir && !ulpi_nxt && !dir_rise && (st != U_REGR_DAT)) begin
                last_rxcmd_u <= ulpi_data_i;
            end

            // 1 ms SOF timer
            if (u_sof_en) begin
                if (sof_cnt + 16'd1 >= SOF_PERIOD) begin
                    sof_cnt     <= 16'd0;
                    sof_pending <= 1'b1;
                end else begin
                    sof_cnt <= sof_cnt + 16'd1;
                end
            end else begin
                sof_cnt     <= 16'd0;
                sof_pending <= 1'b0;
            end

            // State watchdog (~1.09 ms @ 60 MHz): guarantees busy flags always clear
            if (st == U_IDLE) begin
                u_wdog <= 16'd0;
            end else if (u_wdog == 16'hFFFF) begin
                u_wdog         <= 16'd0;
                sof_wdog_cnt_u <= sof_wdog_cnt_u + 8'd1;
                ulpi_stp       <= 1'b0;
                ulpi_data_o    <= 8'd0;
                if (st >= U_REGW_CMD && st <= U_REGR_DAT) begin
                    reg_rdata_u    <= 8'hFF;
                    reg_done_tog_u <= ~reg_done_tog_u;
                end else if (st >= U_TOK_CMD && st != U_SOF_GAP) begin
                    xfer_res_u      <= 2'd3;
                    xfer_done_tog_u <= ~xfer_done_tog_u;
                end
                st <= U_IDLE;
            end else begin
                u_wdog <= u_wdog + 16'd1;
            end

            if (st == U_IDLE || u_wdog != 16'hFFFF) case (st)
                U_IDLE: begin
                    ulpi_stp    <= 1'b0;
                    ulpi_data_o <= 8'd0;
                    if (ulpi_bus_idle) begin
                        if (sof_pending) begin
                            sof_pending <= 1'b0;
                            sof_cyc_u   <= 8'd0;
                            tok11       <= frame_num_u;
                            frame_num_u <= frame_num_u + 11'd1;
                            ulpi_data_o <= 8'h45; // TXCMD: SOF (PID 0x5)
                            st          <= U_SOF_CMD;
                        end else if (u_reg_req_sync[1] != u_reg_req_seen) begin
                            u_reg_req_seen <= u_reg_req_sync[1];
                            if (reg_is_wr_lat) begin
                                ulpi_data_o <= {2'b10, reg_addr_lat};
                                st          <= U_REGW_CMD;
                            end else begin
                                ulpi_data_o <= {2'b11, reg_addr_lat};
                                st          <= U_REGR_CMD;
                            end
                        end else if ((u_xfer_req_sync[1] != u_xfer_req_seen) &&
                                     (!u_sof_en || sof_cnt < EOF2_GUARD)) begin
                            // EOF2 guard holds new transfers during last 100 us of frame
                            u_xfer_req_seen <= u_xfer_req_sync[1];
                            xfer_cnt_u      <= xfer_cnt_u + 4'd1;
                            last_rx_pid_u   <= 8'd0;
                            last_rx_idx_u   <= 4'd0;
                            tok_cyc_u       <= 8'd0;
                            dat_cyc_cnt_u   <= 10'd0;
                            rx_ev_mask_u    <= 8'd0;
                            wait_rxcmd_u    <= 8'd0;
                            ipg_se0_cyc_u   <= 8'd0;
                            ipg_j_cyc_u     <= 8'd0;
                            ipg_se0_seen_u  <= 1'b0;
                            tok11           <= {xfer_ep_lat, xfer_addr_lat};
                            is_in_xfer      <= (xfer_tok_pid_lat == 4'h9);
                            xfer_crc_err_u  <= 1'b0;
                            rx_len_u        <= 7'd0;
                            ulpi_data_o     <= {4'b0100, xfer_tok_pid_lat};
                            st              <= U_TOK_CMD;
                        end
                    end
                end

                // --- ULPI Register Write ---
                U_REGW_CMD: begin
                    if (ulpi_tx_adv) begin
                        ulpi_data_o <= reg_wdata_lat;
                        st          <= U_REGW_DAT;
                    end
                end
                U_REGW_DAT: begin
                    if (ulpi_tx_adv) begin
                        ulpi_data_o <= 8'd0;
                        ulpi_stp    <= 1'b1;
                        st          <= U_REGW_STP;
                    end
                end
                U_REGW_STP: begin
                    ulpi_stp       <= 1'b0;
                    reg_done_tog_u <= ~reg_done_tog_u;
                    st             <= U_IDLE;
                end

                // --- ULPI Register Read ---
                U_REGR_CMD: begin
                    if (ulpi_tx_adv) begin
                        ulpi_data_o <= 8'd0;
                        wait_cnt    <= 16'd0;
                        st          <= U_REGR_WAIT;
                    end
                end
                U_REGR_WAIT: begin
                    if (ulpi_dir) begin
                        st <= U_REGR_DAT; // turnaround cycle done on next edge
                    end else if (wait_cnt > 16'd64) begin
                        reg_rdata_u    <= 8'hFF;
                        reg_done_tog_u <= ~reg_done_tog_u;
                        st             <= U_IDLE;
                    end else begin
                        wait_cnt <= wait_cnt + 16'd1;
                    end
                end
                U_REGR_DAT: begin
                    if (ulpi_dir && !ulpi_nxt) begin
                        reg_rdata_u    <= ulpi_data_i;
                        reg_done_tog_u <= ~reg_done_tog_u;
                        st             <= U_IDLE;
                    end else if (!ulpi_dir) begin
                        reg_rdata_u    <= 8'hFF;
                        reg_done_tog_u <= ~reg_done_tog_u;
                        st             <= U_IDLE;
                    end
                end

                // --- Hardware SOF ---
                U_SOF_CMD: begin
                    if (sof_cyc_u != 8'hFF) sof_cyc_u <= sof_cyc_u + 8'd1;
                    if (ulpi_tx_adv) begin
                        ulpi_data_o <= tok11[7:0];
                        st          <= U_SOF_B0;
                    end
                end
                U_SOF_B0: begin
                    if (sof_cyc_u != 8'hFF) sof_cyc_u <= sof_cyc_u + 8'd1;
                    if (ulpi_tx_adv) begin
                        ulpi_data_o <= {tok_crc5, tok11[10:8]};
                        st          <= U_SOF_B1;
                    end
                end
                U_SOF_B1: begin
                    if (sof_cyc_u != 8'hFF) sof_cyc_u <= sof_cyc_u + 8'd1;
                    if (ulpi_tx_adv) begin
                        ulpi_data_o <= 8'd0;
                        ulpi_stp    <= 1'b1;
                        st          <= U_SOF_STP;
                    end
                end
                U_SOF_STP: begin
                    ulpi_stp <= 1'b0;
                    wait_cnt <= 16'd0;
                    st       <= U_SOF_GAP;
                end
                U_SOF_GAP: begin
                    if (wait_cnt >= 16'd190 && ulpi_bus_idle) begin
                        st <= U_IDLE;
                    end else begin
                        wait_cnt <= wait_cnt + 16'd1;
                    end
                end

                // --- Token (SETUP / IN / OUT) ---
                U_TOK_CMD: begin
                    if (tok_cyc_u != 8'hFF) tok_cyc_u <= tok_cyc_u + 8'd1;
                    if (ulpi_tx_adv) begin
                        ulpi_data_o <= tok11[7:0];
                        st          <= U_TOK_B0;
                    end
                end
                U_TOK_B0: begin
                    if (tok_cyc_u != 8'hFF) tok_cyc_u <= tok_cyc_u + 8'd1;
                    if (ulpi_tx_adv) begin
                        ulpi_data_o <= {tok_crc5, tok11[10:8]};
                        st          <= U_TOK_B1;
                    end
                end
                U_TOK_B1: begin
                    if (tok_cyc_u != 8'hFF) tok_cyc_u <= tok_cyc_u + 8'd1;
                    if (ulpi_tx_adv) begin
                        ulpi_data_o <= 8'd0;
                        ulpi_stp    <= 1'b1;
                        st          <= U_TOK_STP;
                    end
                end
                U_TOK_STP: begin
                    ulpi_stp <= 1'b0;
                    wait_cnt <= 16'd0;
                    if (is_in_xfer) begin
                        rx_got_pkt <= 1'b0;
                        rx_idx     <= 7'd0;
                        rx_crc16   <= 16'hFFFF;
                        rx_pid     <= 8'd0;
                        st         <= U_WAIT_RX;
                    end else begin
                        st <= U_IPG;
                    end
                end

                // --- Inter-packet gap before OUT/SETUP DATA (USB3300 TX FIFO serialization) ---
                U_IPG: begin
                    if (ulpi_dir) rx_ev_mask_u[4] <= 1'b1;
                    if (ulpi_dir && !ulpi_nxt && !dir_rise) begin
                        if (ulpi_data_i[1:0] == 2'b00) begin
                            rx_ev_mask_u[5] <= 1'b1;
                            if (!ipg_se0_seen_u) begin
                                ipg_se0_seen_u <= 1'b1;
                                ipg_se0_cyc_u  <= (wait_cnt > 16'd255) ? 8'hFF : wait_cnt[7:0];
                            end
                        end else if (ulpi_data_i[1:0] == 2'b01 && ipg_se0_seen_u && ipg_j_cyc_u == 8'd0) begin
                            ipg_j_cyc_u <= (wait_cnt > 16'd255) ? 8'hFF : wait_cnt[7:0];
                        end
                    end
                    if ((wait_cnt >= (xfer_ls_lat ? 16'd920 : {4'd0, ipg_fs_sys})) && ulpi_bus_idle) begin
                        tx_idx      <= 7'd0;
                        tx_crc16    <= 16'hFFFF;
                        ulpi_data_o <= {4'b0100, xfer_data_pid_lat};
                        st          <= U_DAT_CMD;
                    end else begin
                        wait_cnt <= wait_cnt + 16'd1;
                    end
                end

                // --- Data Packet TX ---
                U_DAT_CMD: begin
                    if (dat_cyc_cnt_u == 10'd0 && !ulpi_tx_adv) rx_ev_mask_u[7] <= 1'b1;
                    if (dat_cyc_cnt_u != 10'h3FF) dat_cyc_cnt_u <= dat_cyc_cnt_u + 10'd1;
                    if (ulpi_tx_adv) begin
                        if (xfer_txlen_lat == 7'd0) begin
                            ulpi_data_o <= 8'h00; // ~16'hFFFF low byte
                            st          <= U_DAT_CRC0;
                        end else begin
                            ulpi_data_o <= tx_buf[0];
                            st          <= U_DAT_PAY;
                        end
                    end
                end
                U_DAT_PAY: begin
                    if (dat_cyc_cnt_u != 10'h3FF) dat_cyc_cnt_u <= dat_cyc_cnt_u + 10'd1;
                    if (ulpi_tx_adv) begin
                        tx_crc16 <= tx_crc16_next;
                        if (tx_idx + 7'd1 >= xfer_txlen_lat) begin
                            ulpi_data_o <= ~tx_crc16_next[7:0];
                            st          <= U_DAT_CRC0;
                        end else begin
                            tx_idx      <= tx_idx + 7'd1;
                            ulpi_data_o <= tx_buf[tx_idx[5:0] + 6'd1];
                        end
                    end
                end
                U_DAT_CRC0: begin
                    if (dat_cyc_cnt_u != 10'h3FF) dat_cyc_cnt_u <= dat_cyc_cnt_u + 10'd1;
                    if (ulpi_tx_adv) begin
                        ulpi_data_o <= ~tx_crc16[15:8];
                        st          <= U_DAT_CRC1;
                    end
                end
                U_DAT_CRC1: begin
                    if (dat_cyc_cnt_u != 10'h3FF) dat_cyc_cnt_u <= dat_cyc_cnt_u + 10'd1;
                    if (ulpi_tx_adv) begin
                        ulpi_data_o <= 8'd0;
                        ulpi_stp    <= 1'b1;
                        st          <= U_DAT_STP;
                    end
                end
                U_DAT_STP: begin
                    ulpi_stp   <= 1'b0;
                    wait_cnt   <= 16'd0;
                    rx_got_pkt <= 1'b0;
                    rx_idx     <= 7'd0;
                    rx_crc16   <= 16'hFFFF;
                    rx_pid     <= 8'd0;
                    st         <= U_WAIT_RX;
                end

                // --- Wait for device handshake (SETUP/OUT) or DATA/handshake (IN) ---
                U_WAIT_RX: begin
                    if (ulpi_dir) rx_ev_mask_u[0] <= 1'b1;
                    if (ulpi_dir && !ulpi_nxt && !dir_rise) begin
                        wait_rxcmd_u <= ulpi_data_i;
                        if (ulpi_data_i[5:4] == 2'b01) rx_ev_mask_u[1] <= 1'b1;
                        if (ulpi_data_i[5:4] == 2'b11) rx_ev_mask_u[2] <= 1'b1;
                        if (ulpi_data_i[1:0] == 2'b00) rx_ev_mask_u[5] <= 1'b1;
                        if (ulpi_data_i[1:0] == 2'b10) rx_ev_mask_u[6] <= 1'b1;
                    end
                    if (ulpi_dir && ulpi_nxt && !dir_rise) begin
                        rx_ev_mask_u[3] <= 1'b1;
                        rx_pid        <= ulpi_data_i;
                        last_rx_pid_u <= ulpi_data_i;
                        rx_got_pkt <= 1'b1;
                        rx_idx     <= 7'd0;
                        rx_crc16   <= 16'hFFFF;
                        st         <= U_RX_PKT;
                    end else if (wait_cnt >= rx_timeout_max) begin
                        xfer_res_u <= 2'd3; // timeout
                        st         <= U_FINISH;
                    end else begin
                        wait_cnt <= wait_cnt + 16'd1;
                    end
                end

                U_RX_PKT: begin
                    if (rx_in_data) begin
                        if (rx_idx < 7'd66) begin
                            if (rx_idx < 7'd64) begin
                                rx_buf[rx_idx[5:0]] <= ulpi_data_i;
                            end
                            rx_idx   <= rx_idx + 7'd1;
                            rx_crc16 <= rx_crc16_next;
                        end
                    end else if (!ulpi_dir && rx_got_pkt) begin
                        last_rx_idx_u <= (rx_idx > 7'd15) ? 4'hF : rx_idx[3:0];
                        if (is_in_xfer) begin
                            if (rx_pid == 8'hC3 || rx_pid == 8'h4B) begin
                                // DATA0 / DATA1: verify USB CRC-16 residue (0xB001)
                                if (rx_idx >= 7'd2 && rx_crc16 == 16'hB001) begin
                                    rx_len_u   <= rx_idx - 7'd2;
                                    xfer_res_u <= 2'd0; // ACK
                                    wait_cnt   <= 16'd0;
                                    st         <= U_ACK_GAP;
                                end else begin
                                    xfer_crc_err_u <= 1'b1;
                                    xfer_res_u     <= 2'd3; // CRC err
                                    st             <= U_FINISH;
                                end
                            end else if (rx_pid == 8'h5A) begin
                                xfer_res_u <= 2'd1; // NAK
                                st         <= U_FINISH;
                            end else if (rx_pid == 8'h1E) begin
                                xfer_res_u <= 2'd2; // STALL
                                st         <= U_FINISH;
                            end else begin
                                xfer_res_u <= 2'd3;
                                st         <= U_FINISH;
                            end
                        end else begin
                            // SETUP / OUT handshake
                            if (rx_pid == 8'hD2)      xfer_res_u <= 2'd0; // ACK
                            else if (rx_pid == 8'h5A) xfer_res_u <= 2'd1; // NAK
                            else if (rx_pid == 8'h1E) xfer_res_u <= 2'd2; // STALL
                            else                      xfer_res_u <= 2'd3; // ERR
                            st <= U_FINISH;
                        end
                    end
                end

                // --- Host ACK after valid IN DATA ---
                U_ACK_GAP: begin
                    if (wait_cnt >= 16'd16 && ulpi_bus_idle) begin
                        ulpi_data_o <= 8'h42; // TXCMD: ACK (PID 0x2)
                        st          <= U_ACK_CMD;
                    end else begin
                        wait_cnt <= wait_cnt + 16'd1;
                    end
                end
                U_ACK_CMD: begin
                    if (ulpi_tx_adv) begin
                        ulpi_data_o <= 8'd0;
                        ulpi_stp    <= 1'b1;
                        st          <= U_ACK_STP;
                    end
                end
                U_ACK_STP: begin
                    ulpi_stp <= 1'b0;
                    wait_cnt <= 16'd0;
                    st       <= U_ACK_POST;
                end
                U_ACK_POST: begin
                    if ((wait_cnt >= (xfer_ls_lat ? 16'd950 : 16'd120)) && ulpi_bus_idle) begin
                        st <= U_FINISH;
                    end else begin
                        wait_cnt <= wait_cnt + 16'd1;
                    end
                end

                U_FINISH: begin
                    xfer_done_tog_u <= ~xfer_done_tog_u;
                    st              <= U_IDLE;
                end

                default: st <= U_IDLE;
            endcase
        end
    end

endmodule
