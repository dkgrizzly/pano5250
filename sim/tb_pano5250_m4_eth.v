// SPDX-License-Identifier: MIT
// Pano5250 — M4 Ethernet MAC testbench (CRC-32, IPv4 & raw IEEE 802.2 loopback)

`timescale 1ns/1ps

module tb_pano5250_m4_eth;

    reg clk = 1'b0;
    always #5 clk = ~clk;
    reg rst = 1'b1;

    reg         sel = 1'b0;
    reg  [4:0]  addr = 5'd0;
    reg         we = 1'b0;
    reg  [31:0] wdata = 32'd0;
    wire [31:0] rdata;
    wire        tx_en;
    wire [7:0]  txd;
    reg         inj_dv = 1'b0;
    reg  [7:0]  inj_d  = 8'd0;
    reg         use_inj = 1'b0;

    pano5250_eth_mac dut (
        .clk   (clk),
        .rst   (rst),
        .sel   (sel),
        .addr  (addr),
        .we    (we),
        .wdata (wdata),
        .rdata (rdata),
        .tx_en (tx_en),
        .txd   (txd),
        .rx_dv (use_inj ? inj_dv : 1'b0),
        .rxd   (use_inj ? inj_d  : 8'd0)
    );

    integer pass_cnt = 0;
    integer fail_cnt = 0;
    integer i;
    reg [7:0] rx_out [0:63];

    task mac_wr;
        input [4:0]  a;
        input [31:0] d;
        begin
            @(negedge clk);
            sel = 1'b1; we = 1'b1; addr = a; wdata = d;
            @(posedge clk);
            @(negedge clk);
            sel = 1'b0; we = 1'b0;
        end
    endtask

    task mac_rd;
        input  [4:0]  a;
        output [31:0] d;
        begin
            @(negedge clk);
            sel = 1'b1; we = 1'b0; addr = a;
            @(posedge clk);
            d = rdata;
            @(negedge clk);
            sel = 1'b0;
        end
    endtask

    reg [31:0] st;
    reg [31:0] rlen;
    reg [31:0] rb;

    task send_and_check_frame;
        input [255:0] label;
        input [15:0]  etype_or_len;
        begin
            // 18-byte minimal frame (dst 6 + src 6 + len/type 2 + 4B payload)
            mac_wr(5'h08, 32'h02); mac_wr(5'h08, 32'h52); mac_wr(5'h08, 32'h50);
            mac_wr(5'h08, 32'h00); mac_wr(5'h08, 32'h00); mac_wr(5'h08, 32'h02);
            mac_wr(5'h08, 32'h02); mac_wr(5'h08, 32'h52); mac_wr(5'h08, 32'h50);
            mac_wr(5'h08, 32'h00); mac_wr(5'h08, 32'h00); mac_wr(5'h08, 32'h01);
            mac_wr(5'h08, {24'd0, etype_or_len[15:8]});
            mac_wr(5'h08, {24'd0, etype_or_len[7:0]});
            mac_wr(5'h08, 32'h04); // DSAP 0x04
            mac_wr(5'h08, 32'h04); // SSAP 0x04
            mac_wr(5'h08, 32'h7F); // SABME
            mac_wr(5'h08, 32'h00);
            mac_wr(5'h0C, 32'h01); // Start TX

            repeat (60) @(posedge clk);
            mac_rd(5'h04, st);
            mac_rd(5'h14, rlen);
            if (st[1] === 1'b1 && st[2] === 1'b0 && rlen === 32'd18) begin
                pass_cnt = pass_cnt + 1;
            end else begin
                $display("FAIL [%0s]: st=0x%08h rlen=%0d", label, st, rlen);
                fail_cnt = fail_cnt + 1;
            end
            // Read back DSAP byte at offset 14 (first read primes BRAM q)
            for (i = 0; i < 18; i = i + 1) begin
                mac_rd(5'h10, rb);
                rx_out[i] = rb[7:0];
            end
            if (rx_out[12] === etype_or_len[15:8] && rx_out[13] === etype_or_len[7:0] && rx_out[14] === 8'h04)
                pass_cnt = pass_cnt + 1;
            else begin
                $display("FAIL [%0s payload]: [12]=%02h [13]=%02h [14]=%02h",
                         label, rx_out[12], rx_out[13], rx_out[14]);
                fail_cnt = fail_cnt + 1;
            end
            mac_wr(5'h14, 32'h0); // clear RX ready
        end
    endtask

    initial begin
        repeat (5) @(posedge clk);
        rst = 1'b0;

        // Enable TX, RX, and internal loopback
        mac_wr(5'h00, 32'h07);

        // 1. Loopback IPv4 EtherType (0x0800)
        send_and_check_frame("IPv4 loopback", 16'h0800);

        // 2. Loopback raw IEEE 802.3/802.2 LLC2 frame (length = 4)
        send_and_check_frame("LLC2 raw L2 loopback", 16'h0004);

        // 3. Inject frame with bad CRC -> must set rx_crc_err_sticky and NOT rx_frame_ready
        mac_wr(5'h00, 32'h03); // disable loopback
        use_inj = 1'b1;
        @(negedge clk);
        inj_dv = 1'b1;
        for (i = 0; i < 7; i = i + 1) begin inj_d = 8'h55; @(negedge clk); end
        inj_d = 8'hD5; @(negedge clk);
        for (i = 0; i < 20; i = i + 1) begin inj_d = 8'hAA; @(negedge clk); end
        inj_dv = 1'b0;
        repeat (5) @(posedge clk);
        mac_rd(5'h04, st);
        if (st[1] === 1'b0 && st[2] === 1'b1) pass_cnt = pass_cnt + 1;
        else begin $display("FAIL [bad CRC drop]: st=0x%08h", st); fail_cnt = fail_cnt + 1; end

        $display("=============================================");
        $display("Pano5250 M4 Eth MAC Testbench: %0d PASS, %0d FAIL", pass_cnt, fail_cnt);
        $display("=============================================");
        if (fail_cnt != 0) $fatal(1, "M4 eth testbench failed");
        $finish;
    end

endmodule
