// SPDX-License-Identifier: MIT
// Pano5250 — Self-checking testbench for pano5250_isp1760_bridge

`timescale 1ns/1ps

module tb_pano5250_g1_usb;

    reg         clk = 1'b0;
    always #20 clk = ~clk;

    reg         rst = 1'b1;
    reg         usb_dcm_locked = 1'b0;
    reg         sel = 1'b0;
    reg  [18:0] addr = 19'd0;
    reg  [31:0] wdata = 32'd0;
    reg  [3:0]  wstrb = 4'd0;
    wire [31:0] rdata;
    wire        ready;

    wire        usb_cs_n, usb_rd_n, usb_wr_n;
    reg         usb_irq = 1'b1;
    wire [17:1] usb_a;
    wire [15:0] usb_d_o;
    wire        usb_d_oe;
    reg  [15:0] usb_d_i = 16'h0000;

    reg         uhub_hs_ind = 1'b0;
    wire        uhub_scl_oe_n, uhub_sda_oe_n;
    reg         uhub_scl_i = 1'b1;
    reg         uhub_sda_i = 1'b1;

    pano5250_isp1760_bridge #(.CLK_MHZ(25)) dut (
        .clk            (clk),
        .rst            (rst),
        .usb_dcm_locked (usb_dcm_locked),
        .sel            (sel),
        .addr           (addr),
        .wdata          (wdata),
        .wstrb          (wstrb),
        .rdata          (rdata),
        .ready          (ready),
        .usb_cs_n       (usb_cs_n),
        .usb_rd_n       (usb_rd_n),
        .usb_wr_n       (usb_wr_n),
        .usb_irq        (usb_irq),
        .usb_a          (usb_a),
        .usb_d_o        (usb_d_o),
        .usb_d_i        (usb_d_i),
        .usb_d_oe       (usb_d_oe),
        .uhub_hs_ind    (uhub_hs_ind),
        .uhub_scl_oe_n  (uhub_scl_oe_n),
        .uhub_scl_i     (uhub_scl_i),
        .uhub_sda_oe_n  (uhub_sda_oe_n),
        .uhub_sda_i     (uhub_sda_i)
    );

    // Simple behavioral 16-bit ISP1760BE register bank (0x0304 CHIP_ID, 0x0308 SCRATCH)
    reg [15:0] mem [0:511];
    integer i;
    initial begin
        for (i = 0; i < 512; i = i + 1) mem[i] = 16'd0;
        mem[19'h0304 >> 1] = 16'h1761;
        mem[19'h0306 >> 1] = 16'h0001;
    end

    integer wr_count = 0;
    always @(negedge usb_wr_n) begin
        if (!usb_cs_n && usb_d_oe) begin
            mem[usb_a[9:1]] <= usb_d_o;
            wr_count = wr_count + 1;
        end
    end

    always @(*) begin
        if (!usb_cs_n && !usb_rd_n)
            usb_d_i = mem[usb_a[9:1]];
        else
            usb_d_i = 16'hZZZZ;
    end

    integer pass_cnt = 0;
    integer fail_cnt = 0;

    task check_eq;
        input [255:0] name;
        input [31:0]  got;
        input [31:0]  exp;
        begin
            if (got === exp) pass_cnt = pass_cnt + 1;
            else begin
                $display("FAIL [%0s]: got 0x%08h exp 0x%08h", name, got, exp);
                fail_cnt = fail_cnt + 1;
            end
        end
    endtask

    task bus_write;
        input [18:0] a;
        input [31:0] d;
        input [3:0]  s;
        integer t;
        begin
            @(negedge clk);
            sel = 1'b1; addr = a; wdata = d; wstrb = s;
            t = 0;
            while (!ready && t < 40) begin
                @(posedge clk); #1;
                t = t + 1;
            end
            @(negedge clk);
            sel = 1'b0; wstrb = 4'd0;
        end
    endtask

    task bus_read;
        input  [18:0] a;
        output [31:0] d;
        integer t;
        begin
            @(negedge clk);
            sel = 1'b1; addr = a; wstrb = 4'd0;
            t = 0;
            while (!ready && t < 40) begin
                @(posedge clk); #1;
                t = t + 1;
            end
            d = rdata;
            @(negedge clk);
            sel = 1'b0;
        end
    endtask

    reg [31:0] val;

    initial begin
        repeat (4) @(posedge clk);
        rst = 1'b0;
        usb_dcm_locked = 1'b1;
        uhub_hs_ind = 1'b1;
        repeat (4) @(posedge clk);

        // 1. Local CSRs
        bus_read(19'h40004, val);
        check_eq("STAT dcm+hs+irq", val & 32'h07, 32'h07);
        bus_write(19'h40008, 32'h00, 4'b1111);
        @(posedge clk);
        check_eq("I2C SCL low", {31'd0, uhub_scl_oe_n}, 32'd0);
        check_eq("I2C SDA low", {31'd0, uhub_sda_oe_n}, 32'd0);
        bus_write(19'h40008, 32'h03, 4'b1111);
        @(posedge clk);
        check_eq("I2C released", {30'd0, uhub_sda_oe_n, uhub_scl_oe_n}, 32'd3);

        // 2. 32-bit CHIP_ID read (two 16-bit cycles)
        bus_read(19'h00304, val);
        check_eq("ISP CHIP_ID", val, 32'h0001_1761);

        // 3. 32-bit SCRATCH write & readback
        bus_write(19'h00308, 32'hA55A_1234, 4'b1111);
        bus_read(19'h00308, val);
        check_eq("ISP SCRATCH 32b", val, 32'hA55A_1234);

        // 4. 16-bit halfword write (low half only)
        bus_write(19'h00308, 32'h0000_BEEF, 4'b0011);
        bus_read(19'h00308, val);
        check_eq("ISP SCRATCH lo16", val, 32'hA55A_BEEF);

        // 5. 16-bit halfword write (high half only)
        bus_write(19'h00308, 32'hCAFE_0000, 4'b1100);
        bus_read(19'h00308, val);
        check_eq("ISP SCRATCH hi16", val, 32'hCAFE_BEEF);

        $display("=============================================");
        $display("Pano5250 G1 ISP1760 Bridge Test: %0d PASS, %0d FAIL (wr=%0d)",
                 pass_cnt, fail_cnt, wr_count);
        $display("=============================================");
        if (fail_cnt != 0) $fatal(1, "G1 USB bridge testbench failed");
        $finish;
    end

endmodule
