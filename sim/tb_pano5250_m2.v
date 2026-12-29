// SPDX-License-Identifier: MIT
// Pano5250 — M2 testbench: Dual-head display CSRs & WM8750 I2S audio tone

`timescale 1ns/1ps

module tb_pano5250_m2;

    reg clk = 1'b0;
    always #5 clk = ~clk;
    reg rst = 1'b1;

    reg         aud_sel = 1'b0;
    reg  [3:0]  aud_addr = 4'd0;
    reg         aud_we = 1'b0;
    reg  [31:0] aud_wdata = 32'd0;
    wire [31:0] aud_rdata;
    wire        bclk, daclrc, dacdat, scl_o, sda_o;

    pano5250_audio #(.BCLK_DIV(16'd2)) u_aud (
        .clk        (clk),
        .rst        (rst),
        .sel        (aud_sel),
        .addr       (aud_addr),
        .we         (aud_we),
        .wdata      (aud_wdata),
        .rdata      (aud_rdata),
        .i2s_bclk   (bclk),
        .i2s_daclrc (daclrc),
        .i2s_dacdat (dacdat),
        .i2c_scl_o  (scl_o),
        .i2c_sda_o  (sda_o),
        .i2c_scl_i  (1'b1),
        .i2c_sda_i  (1'b0)
    );

    integer pass_cnt = 0;
    integer fail_cnt = 0;
    integer dac_toggles = 0;
    integer bclk_toggles = 0;
    reg prev_dac = 1'b0;
    reg prev_bclk = 1'b0;

    always @(posedge clk) begin
        if (!rst) begin
            if (dacdat !== prev_dac) dac_toggles <= dac_toggles + 1;
            if (bclk !== prev_bclk)  bclk_toggles <= bclk_toggles + 1;
            prev_dac  <= dacdat;
            prev_bclk <= bclk;
        end
    end

    task aud_wr;
        input [3:0]  a;
        input [31:0] d;
        begin
            @(negedge clk);
            aud_sel = 1'b1; aud_we = 1'b1; aud_addr = a; aud_wdata = d;
            @(posedge clk);
            @(negedge clk);
            aud_sel = 1'b0; aud_we = 1'b0;
        end
    endtask

    initial begin
        repeat (5) @(posedge clk);
        rst = 1'b0;

        // Configure fast tone & duration and trigger bell
        aud_wr(4'h4, 32'd1);   // tone_div = 1
        aud_wr(4'h8, 32'd12);  // duration = 12 samples
        aud_wr(4'hC, 32'd1);   // scl=1, sda=0
        aud_wr(4'h0, 32'd1);   // trigger bell

        repeat (1600) @(posedge clk);

        if (bclk_toggles > 20) pass_cnt = pass_cnt + 1;
        else begin $display("FAIL [I2S bclk toggles]: %0d", bclk_toggles); fail_cnt = fail_cnt + 1; end

        if (dac_toggles > 4) pass_cnt = pass_cnt + 1;
        else begin $display("FAIL [I2S dacdat toggles]: %0d", dac_toggles); fail_cnt = fail_cnt + 1; end

        if (scl_o === 1'b1 && sda_o === 1'b0) pass_cnt = pass_cnt + 1;
        else begin $display("FAIL [I2C GPIO]: scl=%b sda=%b", scl_o, sda_o); fail_cnt = fail_cnt + 1; end

        // Verify keyclick trigger
        aud_wr(4'h0, 32'd2);
        aud_addr = 4'h0;
        @(posedge clk);
        if (aud_rdata[2] === 1'b1) pass_cnt = pass_cnt + 1;
        else begin $display("FAIL [keyclick active]: rdata=0x%08h", aud_rdata); fail_cnt = fail_cnt + 1; end

        $display("=============================================");
        $display("Pano5250 M2 Audio Testbench: %0d PASS, %0d FAIL", pass_cnt, fail_cnt);
        $display("=============================================");
        if (fail_cnt != 0) $fatal(1, "M2 testbench failed");
        $finish;
    end

endmodule
