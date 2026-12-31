// SPDX-License-Identifier: MIT
// Pano5250 — Phase H3 testbench for clean-room USB3300 ULPI 1.1 Host Controller

`timescale 1ns/1ps

module tb_pano5250_h3_ulpi;

    reg        clk = 1'b0;       // 50 MHz sys_clk
    reg        ulpi_clk = 1'b0;  // 60 MHz ulpi_clk
    reg        rst = 1'b1;

    always #10    clk      = ~clk;
    always #8.333 ulpi_clk = ~ulpi_clk;

    reg        sel = 1'b0;
    reg [5:0]  addr = 6'd0;
    reg        we = 1'b0;
    reg [31:0] wdata = 32'd0;
    wire [31:0] rdata;

    wire       usb_phy_rst, uhub_reset_n;
    reg        ulpi_dir = 1'b0;
    reg        ulpi_nxt = 1'b0;
    wire       ulpi_stp;
    wire [7:0] ulpi_data_o;
    reg  [7:0] ulpi_data_i = 8'd0;
    wire       ulpi_data_t;

    pano5250_ulpi_host #(
        .SOF_PERIOD (16'd400),
        .EOF2_GUARD (16'd320)
    ) dut (
        .clk             (clk),
        .rst             (rst),
        .sel             (sel),
        .addr            (addr),
        .we              (we),
        .wdata           (wdata),
        .rdata           (rdata),
        .usb_phy_rst     (usb_phy_rst),
        .uhub_reset_n    (uhub_reset_n),
        .ulpi_pll_locked (1'b1),
        .ulpi_clk        (ulpi_clk),
        .ulpi_dir        (ulpi_dir),
        .ulpi_nxt        (ulpi_nxt),
        .ulpi_stp        (ulpi_stp),
        .ulpi_data_o     (ulpi_data_o),
        .ulpi_data_i     (ulpi_data_i),
        .ulpi_data_t     (ulpi_data_t)
    );

    // Helpers matching USB 2.0 CRC-5 and CRC-16
    function [4:0] calc_crc5;
        input [10:0] d;
        integer i;
        reg [4:0] c;
        reg fb;
        begin
            c = 5'h1F;
            for (i = 0; i < 11; i = i + 1) begin
                fb = d[i] ^ c[0];
                c  = {1'b0, c[4:1]};
                if (fb) c = c ^ 5'h14;
            end
            calc_crc5 = ~c;
        end
    endfunction

    function [15:0] calc_crc16_byte;
        input [15:0] crc_in;
        input [7:0]  d;
        integer i;
        reg [15:0] c;
        begin
            c = crc_in ^ {8'd0, d};
            for (i = 0; i < 8; i = i + 1) begin
                if (c[0]) c = (c >> 1) ^ 16'hA001;
                else      c = c >> 1;
            end
            calc_crc16_byte = c;
        end
    endfunction

    // Behavioral ULPI 1.1 PHY model
    reg [7:0] phy_regs [0:63];
    reg [7:0] tx_cap [0:31];
    integer   tx_cap_len = 0;
    reg [7:0] last_tx_cmd = 8'd0;
    reg [7:0] last_tok_b0 = 8'd0, last_tok_b1 = 8'd0;
    reg [7:0] last_data_cap [0:31];
    integer   last_data_len = 0;
    integer   sof_seen = 0;
    integer   ack_seen = 0;

    // Next IN response mode: 0=DATA1(8B good), 1=NAK, 2=STALL, 3=DATA1(bad CRC)
    integer in_mode = 0;

    task phy_send_rx;
        input [7:0] pid;
        input integer pay_len;
        input integer corrupt_crc;
        reg [7:0] pay [0:15];
        reg [15:0] crc;
        integer j;
        begin
            pay[0] = 8'h00; pay[1] = 8'h00; pay[2] = 8'h04; pay[3] = 8'h00;
            pay[4] = 8'h00; pay[5] = 8'h00; pay[6] = 8'h00; pay[7] = 8'h00;
            crc = 16'hFFFF;
            // ULPI 1.1 Figure 15 turnaround cycle: DIR=1, NXT=1 with invalid byte (must ignore)
            @(posedge ulpi_clk);
            ulpi_dir    <= 1'b1;
            ulpi_nxt    <= 1'b1;
            ulpi_data_i <= 8'hAA;
            @(posedge ulpi_clk);
            ulpi_nxt    <= 1'b1;
            ulpi_data_i <= pid;
            for (j = 0; j < pay_len; j = j + 1) begin
                @(posedge ulpi_clk);
                ulpi_data_i <= pay[j];
                crc = calc_crc16_byte(crc, pay[j]);
            end
            if (pay_len > 0) begin
                @(posedge ulpi_clk);
                ulpi_data_i <= corrupt_crc ? (~crc[7:0] ^ 8'hFF) : ~crc[7:0];
                @(posedge ulpi_clk);
                ulpi_data_i <= ~crc[15:8];
            end
            // Trailing EOP RXCMD cycle
            @(posedge ulpi_clk);
            ulpi_nxt    <= 1'b0;
            ulpi_data_i <= 8'h01;
            @(posedge ulpi_clk);
            ulpi_dir    <= 1'b0;
            ulpi_nxt    <= 1'b0;
            ulpi_data_i <= 8'h00;
        end
    endtask

    reg [7:0] cmd_byte;
    reg [5:0] reg_a;
    reg       in_tx = 1'b0;

    always @(posedge ulpi_clk) begin
        if (rst) begin
            ulpi_dir <= 1'b0;
            ulpi_nxt <= 1'b0;
            ulpi_data_i <= 8'd0;
            in_tx <= 1'b0;
            tx_cap_len <= 0;
        end else if (!ulpi_dir) begin
            if (!in_tx) begin
                if (ulpi_data_o != 8'h00 && !ulpi_stp) begin
                    cmd_byte = ulpi_data_o;
                    if (cmd_byte[7:6] == 2'b10) begin
                        // Register write
                        reg_a = cmd_byte[5:0];
                        ulpi_nxt <= 1'b1;
                        @(posedge ulpi_clk); // host sees nxt=1, puts data
                        @(posedge ulpi_clk); // accept data
                        phy_regs[reg_a] = ulpi_data_o;
                        @(posedge ulpi_clk); // host drives stp
                        ulpi_nxt <= 1'b0;
                    end else if (cmd_byte[7:6] == 2'b11) begin
                        // Register read
                        reg_a = cmd_byte[5:0];
                        ulpi_nxt <= 1'b1;
                        @(posedge ulpi_clk); // host sees nxt=1
                        ulpi_nxt <= 1'b0;
                        ulpi_dir <= 1'b1;    // turnaround
                        ulpi_data_i <= 8'h00;
                        @(posedge ulpi_clk);
                        ulpi_data_i <= phy_regs[reg_a];
                        @(posedge ulpi_clk);
                        ulpi_dir <= 1'b0;
                        ulpi_data_i <= 8'h00;
                    end else if (cmd_byte[7:4] == 4'b0100) begin
                        // USB TX packet
                        last_tx_cmd = cmd_byte;
                        tx_cap_len  = 0;
                        ulpi_nxt <= 1'b1;
                        @(posedge ulpi_clk); // host sees nxt=1 and drives byte 0
                        in_tx <= 1'b1;
                    end
                end
            end else begin
                if (ulpi_stp) begin
                    ulpi_nxt <= 1'b0;
                    in_tx    <= 1'b0;
                    if (last_tx_cmd == 8'h45) begin
                        sof_seen = sof_seen + 1;
                    end else if (last_tx_cmd == 8'h42) begin
                        ack_seen = ack_seen + 1;
                    end else if (last_tx_cmd == 8'h4D || last_tx_cmd == 8'h41) begin
                        last_tok_b0 = tx_cap[0];
                        last_tok_b1 = tx_cap[1];
                    end else if (last_tx_cmd == 8'h43 || last_tx_cmd == 8'h4B) begin
                        last_data_len = tx_cap_len;
                        begin : copy_d
                            integer m;
                            for (m = 0; m < tx_cap_len; m = m + 1) last_data_cap[m] = tx_cap[m];
                        end
                        repeat (4) @(posedge ulpi_clk);
                        phy_send_rx(8'hD2, 0, 0); // ACK
                    end else if (last_tx_cmd == 8'h49) begin
                        last_tok_b0 = tx_cap[0];
                        last_tok_b1 = tx_cap[1];
                        repeat (4) @(posedge ulpi_clk);
                        if (in_mode == 0)      phy_send_rx(8'h4B, 8, 0); // DATA1 good
                        else if (in_mode == 1) phy_send_rx(8'h5A, 0, 0); // NAK
                        else if (in_mode == 2) phy_send_rx(8'h1E, 0, 0); // STALL
                        else                   phy_send_rx(8'h4B, 8, 1); // DATA1 bad CRC
                    end
                end else begin
                    if (tx_cap_len < 32) tx_cap[tx_cap_len] = ulpi_data_o;
                    tx_cap_len = tx_cap_len + 1;
                end
            end
        end
    end

    // MMIO helpers
    task mmio_wr;
        input [5:0]  a;
        input [31:0] d;
        begin
            @(posedge clk);
            sel <= 1'b1; we <= 1'b1; addr <= a; wdata <= d;
            @(posedge clk);
            sel <= 1'b0; we <= 1'b0;
            @(posedge clk);
        end
    endtask

    task mmio_rd;
        input  [5:0]  a;
        output [31:0] d;
        begin
            @(posedge clk);
            sel <= 1'b1; we <= 1'b0; addr <= a;
            @(posedge clk);
            d = rdata;
            sel <= 1'b0;
            @(posedge clk);
        end
    endtask

    task wait_reg;
        reg [31:0] s;
        integer t;
        begin
            s = 32'h8000_0000;
            for (t = 0; t < 200 && s[31]; t = t + 1) mmio_rd(6'h08, s);
        end
    endtask

    task wait_xfer;
        output [31:0] s;
        integer t;
        begin
            s = 32'h1;
            for (t = 0; t < 400 && s[0]; t = t + 1) mmio_rd(6'h04, s);
        end
    endtask

    integer pass_cnt = 0;
    integer fail_cnt = 0;
    integer k;
    reg [31:0] v, st;
    reg [15:0] exp_crc;
    reg [4:0]  exp_c5;

    initial begin
        for (k = 0; k < 64; k = k + 1) phy_regs[k] = 8'd0;
        phy_regs[0] = 8'h24; // SMSC VID lo
        phy_regs[1] = 8'h04; // SMSC VID hi

        #100;
        @(posedge clk);
        rst = 1'b0;
        repeat (10) @(posedge clk);

        // 1. ULPI Register write & read (VID=0x0424)
        mmio_wr(6'h08, 32'h810A_0066); // write reg 0x0A = 0x66
        wait_reg();
        mmio_wr(6'h08, 32'h8000_0000); // read reg 0x00
        wait_reg();
        mmio_rd(6'h08, v);
        if (phy_regs[8'h0A] == 8'h66 && v[7:0] == 8'h24) begin
            pass_cnt = pass_cnt + 1;
            $display("PASS 1: ULPI reg write 0x0A=0x66 & read VID_LO=0x24");
        end else begin
            fail_cnt = fail_cnt + 1;
            $display("FAIL 1: reg0A=%02h rdata=%08h", phy_regs[8'h0A], v);
        end

        // 2. SETUP + DATA0 (8B) -> ACK with verified CRC-5 & CRC-16
        mmio_wr(6'h10, 8'h80);
        mmio_wr(6'h10, 8'h06);
        mmio_wr(6'h10, 8'h00);
        mmio_wr(6'h10, 8'h01);
        mmio_wr(6'h10, 8'h00);
        mmio_wr(6'h10, 8'h00);
        mmio_wr(6'h10, 8'h12);
        mmio_wr(6'h10, 8'h00);
        mmio_wr(6'h0C, 32'h8D30_0008); // start=1, SETUP(D), DATA0(3), ep=0, addr=0, len=8
        wait_xfer(st);
        exp_c5 = calc_crc5(11'd0);
        exp_crc = 16'hFFFF;
        exp_crc = calc_crc16_byte(exp_crc, 8'h80);
        exp_crc = calc_crc16_byte(exp_crc, 8'h06);
        exp_crc = calc_crc16_byte(exp_crc, 8'h00);
        exp_crc = calc_crc16_byte(exp_crc, 8'h01);
        exp_crc = calc_crc16_byte(exp_crc, 8'h00);
        exp_crc = calc_crc16_byte(exp_crc, 8'h00);
        exp_crc = calc_crc16_byte(exp_crc, 8'h12);
        exp_crc = calc_crc16_byte(exp_crc, 8'h00);
        if (st[3:2] == 2'd0 && last_tok_b1 == {exp_c5, 3'b000} &&
            last_data_len == 10 && last_data_cap[8] == ~exp_crc[7:0] &&
            last_data_cap[9] == ~exp_crc[15:8]) begin
            pass_cnt = pass_cnt + 1;
            $display("PASS 2: SETUP+DATA0 CRC-5/CRC-16 verified & ACKed");
        end else begin
            fail_cnt = fail_cnt + 1;
            $display("FAIL 2: st=%08h tok=%02h%02h exp_c5=%02h dlen=%0d crc=%02h%02h exp=%04h",
                     st, last_tok_b1, last_tok_b0, exp_c5, last_data_len,
                     last_data_cap[9], last_data_cap[8], ~exp_crc);
        end

        // 3. IN -> DATA1 (8B good) -> host ACKs & delivers byte[2]=0x04
        in_mode = 0;
        mmio_wr(6'h0C, 32'h8931_0200); // start=1, IN(9), ep=1, addr=2
        wait_xfer(st);
        mmio_rd(6'h18, v);
        mmio_rd(6'h14, k); // byte 0
        mmio_rd(6'h14, k); // byte 1
        mmio_rd(6'h14, k); // byte 2 = 0x04 ('a')
        if (st[3:2] == 2'd0 && v[6:0] == 7'd8 && k == 32'h04 && ack_seen == 1) begin
            pass_cnt = pass_cnt + 1;
            $display("PASS 3: IN DATA1 8B CRC OK, host ACKed, byte[2]=0x04");
        end else begin
            fail_cnt = fail_cnt + 1;
            $display("FAIL 3: st=%08h rxlen=%0d b2=%02h ack=%0d", st, v[6:0], k, ack_seen);
        end

        // 4. IN -> NAK, STALL, and bad CRC
        in_mode = 1;
        mmio_wr(6'h0C, 32'h8931_0200);
        wait_xfer(st);
        if (st[3:2] == 2'd1) begin
            pass_cnt = pass_cnt + 1;
            $display("PASS 4a: IN NAK detected");
        end else begin
            fail_cnt = fail_cnt + 1;
            $display("FAIL 4a: st=%08h", st);
        end

        in_mode = 2;
        mmio_wr(6'h0C, 32'h8931_0200);
        wait_xfer(st);
        if (st[3:2] == 2'd2) begin
            pass_cnt = pass_cnt + 1;
            $display("PASS 4b: IN STALL detected");
        end else begin
            fail_cnt = fail_cnt + 1;
            $display("FAIL 4b: st=%08h", st);
        end

        in_mode = 3;
        mmio_wr(6'h0C, 32'h8931_0200);
        wait_xfer(st);
        if (st[3:2] == 2'd3 && st[4]) begin
            pass_cnt = pass_cnt + 1;
            $display("PASS 4c: IN bad CRC-16 rejected");
        end else begin
            fail_cnt = fail_cnt + 1;
            $display("FAIL 4c: st=%08h", st);
        end

        // 5. SOF generator & frame counter
        mmio_wr(6'h00, 32'h0000_0006); // phy_rst=0, hub_rst_n=1, sof_en=1
        repeat (1200) @(posedge ulpi_clk);
        mmio_rd(6'h04, st);
        if (sof_seen >= 2 && st[26:16] >= 11'd2) begin
            pass_cnt = pass_cnt + 1;
            $display("PASS 5: SOF emitted (%0d) and frame_num=%0d", sof_seen, st[26:16]);
        end else begin
            fail_cnt = fail_cnt + 1;
            $display("FAIL 5: sof_seen=%0d fnum=%0d", sof_seen, st[26:16]);
        end

        $display("=============================================");
        $display("Pano5250 H3 ULPI Host Testbench: %0d PASS, %0d FAIL", pass_cnt, fail_cnt);
        $display("=============================================");
        if (fail_cnt != 0) $stop;
        $finish;
    end

endmodule
