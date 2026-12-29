// SPDX-License-Identifier: MIT
// Pano5250 — Phase H2 testbench for dual-clock GMII/MII Ethernet MAC and MDIO

`timescale 1ns/1ps

module tb_pano5250_h2_gmii;

    reg        clk = 1'b0;      // 50 MHz sys_clk
    reg        eth_clk = 1'b0;  // 125 MHz / 25 MHz shared loopback clk
    reg        rst = 1'b1;

    reg        sel = 1'b0;
    reg [5:0]  addr = 6'd0;
    reg        we = 1'b0;
    reg [31:0] wdata = 32'd0;
    wire [31:0] rdata;

    wire       mii_mode;
    wire       tx_en;
    wire [7:0] txd;
    reg        rx_dv = 1'b0;
    reg  [7:0] rxd = 8'd0;

    wire       mdc, mdio_o, mdio_oe;
    reg        mdio_slave_drv = 1'b1;
    wire       mdio_i = mdio_oe ? mdio_o : mdio_slave_drv;

    always #10 clk = ~clk;      // 50 MHz
    always #4  eth_clk = ~eth_clk; // 125 MHz

    pano5250_eth_gmii #(
        .MDIO_CLK_DIV (8'd2)
    ) dut (
        .clk        (clk),
        .rst        (rst),
        .sel        (sel),
        .addr       (addr),
        .we         (we),
        .wdata      (wdata),
        .rdata      (rdata),
        .eth_tx_clk (eth_clk),
        .eth_rx_clk (eth_clk),
        .mii_mode   (mii_mode),
        .tx_en      (tx_en),
        .txd        (txd),
        .rx_dv      (rx_dv),
        .rxd        (rxd),
        .mdc        (mdc),
        .mdio_o     (mdio_o),
        .mdio_oe    (mdio_oe),
        .mdio_i     (mdio_i)
    );

    integer pass_cnt = 0;
    integer fail_cnt = 0;

    task mmio_wr;
        input [5:0]  a;
        input [31:0] d;
        begin
            @(posedge clk);
            sel   <= 1'b1;
            we    <= 1'b1;
            addr  <= a;
            wdata <= d;
            @(posedge clk);
            sel   <= 1'b0;
            we    <= 1'b0;
            @(posedge clk);
        end
    endtask

    task mmio_rd;
        input  [5:0]  a;
        output [31:0] d;
        begin
            @(posedge clk);
            sel  <= 1'b1;
            we   <= 1'b0;
            addr <= a;
            @(posedge clk);
            d    = rdata;
            sel  <= 1'b0;
            @(posedge clk);
        end
    endtask

    task check_rx_byte;
        input [7:0] exp;
        input integer idx;
        reg [31:0] v;
        begin
            mmio_rd(6'h10, v);
            if (v[7:0] !== exp) begin
                $display("FAIL: byte[%0d] got %02h exp %02h", idx, v[7:0], exp);
                fail_cnt = fail_cnt + 1;
            end
        end
    endtask

    integer i, k, t;
    reg [31:0] st, rxlen;
    reg [63:0] mdio_cap;
    integer mdio_bits;
    reg [15:0] slave_val;

    // MDIO slave responder: return 16'h0141 for any read
    always @(posedge mdc) begin
        if (rst) begin
            mdio_bits = 0;
            mdio_cap = 64'd0;
            mdio_slave_drv = 1'b1;
        end else begin
            if (mdio_bits < 46) begin
                mdio_cap = {mdio_cap[62:0], mdio_i};
            end
            if (mdio_bits == 46) mdio_slave_drv = 1'b0; // TA bit 0
            else if (mdio_bits >= 47 && mdio_bits < 63) begin
                slave_val = 16'h0141;
                mdio_slave_drv = slave_val[62 - mdio_bits];
            end else begin
                mdio_slave_drv = 1'b1;
            end
            mdio_bits = mdio_bits + 1;
        end
    end

    initial begin
        #100;
        @(posedge clk);
        rst = 1'b0;
        repeat (10) @(posedge clk);

        // --------------------------------------------------------------
        // 1. GMII 8-bit loopback of short 42-byte ARP frame (auto-pad -> 60B)
        // --------------------------------------------------------------
        mmio_wr(6'h00, 32'h0000_0007); // tx_en | rx_en | loopback, mii_mode=0
        for (i = 0; i < 42; i = i + 1) begin
            mmio_wr(6'h08, 32'h0000_00A0 + i);
        end
        mmio_wr(6'h0C, 32'h0000_0001); // start_tx

        st = 32'd0;
        for (t = 0; t < 600 && !st[1]; t = t + 1) begin
            mmio_rd(6'h04, st);
        end
        mmio_rd(6'h14, rxlen);
        if (st[1] && rxlen == 32'd60) begin
            pass_cnt = pass_cnt + 1;
            $display("PASS 1: GMII 42B auto-padded to 60B");
        end else begin
            fail_cnt = fail_cnt + 1;
            $display("FAIL 1: GMII 42B st=%08h rxlen=%0d", st, rxlen);
        end
        // Check first 4 bytes + padded tail byte 59 == 0x00
        check_rx_byte(8'hA0, 0);
        check_rx_byte(8'hA1, 1);
        for (k = 2; k < 42; k = k + 1) check_rx_byte(8'hA0 + k, k);
        for (k = 42; k < 60; k = k + 1) check_rx_byte(8'h00, k);
        mmio_wr(6'h14, 32'h0); // clear

        // --------------------------------------------------------------
        // 2. GMII 8-bit loopback of 80-byte frame
        // --------------------------------------------------------------
        for (i = 0; i < 80; i = i + 1) begin
            mmio_wr(6'h08, (i * 3) & 32'hFF);
        end
        mmio_wr(6'h0C, 32'h0000_0001);
        st = 32'd0;
        for (t = 0; t < 800 && !st[1]; t = t + 1) begin
            mmio_rd(6'h04, st);
        end
        mmio_rd(6'h14, rxlen);
        if (st[1] && rxlen == 32'd80) begin
            pass_cnt = pass_cnt + 1;
            $display("PASS 2: GMII 80B loopback");
        end else begin
            fail_cnt = fail_cnt + 1;
            $display("FAIL 2: GMII 80B st=%08h rxlen=%0d", st, rxlen);
        end
        mmio_wr(6'h14, 32'h0);

        // --------------------------------------------------------------
        // 3. MII 4-bit nibble loopback of 64-byte frame
        // --------------------------------------------------------------
        mmio_wr(6'h00, 32'h0000_000F); // tx_en | rx_en | loopback | mii_mode
        repeat (10) @(posedge clk);
        for (i = 0; i < 64; i = i + 1) begin
            mmio_wr(6'h08, (8'h30 + i) & 32'hFF);
        end
        mmio_wr(6'h0C, 32'h0000_0001);
        st = 32'd0;
        for (t = 0; t < 1200 && !st[1]; t = t + 1) begin
            mmio_rd(6'h04, st);
        end
        mmio_rd(6'h14, rxlen);
        if (st[1] && rxlen == 32'd64 && mii_mode == 1'b1) begin
            pass_cnt = pass_cnt + 1;
            $display("PASS 3: MII 4-bit 64B loopback");
        end else begin
            fail_cnt = fail_cnt + 1;
            $display("FAIL 3: MII 4-bit 64B st=%08h rxlen=%0d mii=%b", st, rxlen, mii_mode);
        end
        for (k = 0; k < 64; k = k + 1) check_rx_byte((8'h30 + k) & 8'hFF, k);
        mmio_wr(6'h14, 32'h0);

        // --------------------------------------------------------------
        // 4. Bad-CRC frame rejection (external GMII RX)
        // --------------------------------------------------------------
        mmio_wr(6'h00, 32'h0000_0003); // rx_en | tx_en, no loopback, GMII
        repeat (10) @(posedge clk);
        for (i = 0; i < 7; i = i + 1) begin
            @(posedge eth_clk); rx_dv <= 1'b1; rxd <= 8'h55;
        end
        @(posedge eth_clk); rx_dv <= 1'b1; rxd <= 8'hD5;
        for (i = 0; i < 64; i = i + 1) begin
            @(posedge eth_clk); rx_dv <= 1'b1; rxd <= 8'hEE;
        end
        @(posedge eth_clk); rx_dv <= 1'b0; rxd <= 8'h00;
        repeat (20) @(posedge clk);
        mmio_rd(6'h04, st);
        if (!st[1] && st[2]) begin
            pass_cnt = pass_cnt + 1;
            $display("PASS 4: Bad-CRC frame rejected (err sticky set)");
        end else begin
            fail_cnt = fail_cnt + 1;
            $display("FAIL 4: Bad-CRC st=%08h", st);
        end
        mmio_wr(6'h14, 32'h0);

        // --------------------------------------------------------------
        // 5. Clause-22 MDIO read (PHY=0, REG=2 -> expects 0x0141)
        // --------------------------------------------------------------
        mdio_bits = 0;
        mmio_wr(6'h20, 32'h8002_0000); // start=1, read, phy=0, reg=2
        st = 32'h8000_0000;
        for (t = 0; t < 600 && st[31]; t = t + 1) begin
            mmio_rd(6'h24, st);
        end
        if (!st[31] && st[15:0] == 16'h0141) begin
            pass_cnt = pass_cnt + 1;
            $display("PASS 5: MDIO Clause-22 read got 0x0141");
        end else begin
            fail_cnt = fail_cnt + 1;
            $display("FAIL 5: MDIO stat=%08h", st);
        end

        $display("=============================================");
        $display("Pano5250 H2 GMII/MII/MDIO Testbench: %0d PASS, %0d FAIL", pass_cnt, fail_cnt);
        $display("=============================================");
        if (fail_cnt != 0) $stop;
        $finish;
    end

endmodule
