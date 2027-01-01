// SPDX-License-Identifier: MIT
// Pano5250 — Self-checking Icarus Verilog testbench for G1 LPDDR controller & SoC bridge

`timescale 1ns / 1ps

module tb_pano5250_g1_lpddr;

    // 100 MHz PHY clock, synchronous 50 MHz controller & 25 MHz SoC bus clock
    reg [2:0] phase = 3'd0;
    always #5 phase = phase + 3'd1;

    wire clk_100 = (phase[0] == 1'b1);
    wire clk_50  = (phase[1:0] == 2'd1 || phase[1:0] == 2'd2);
    wire clk_25  = (phase >= 3'd1 && phase <= 3'd4);

    reg         rst = 1'b1;

    // Simulated PicoRV32 bus
    reg         mem_valid = 1'b0;
    reg  [31:0] mem_addr  = 32'd0;
    reg  [31:0] mem_wdata = 32'd0;
    reg  [3:0]  mem_wstrb = 4'd0;
    wire        mem_ready;
    wire [31:0] mem_rdata;

    wire sel_lpddr_csr = mem_valid && (mem_addr[31:12] == 20'h20007);
    wire sel_lpddr     = mem_valid && (mem_addr[31:25] == 7'b0100000);
    wire bus_we        = |mem_wstrb;

    wire        lpddr_init_done, lpddr_rvalid, lpddr_ready;
    wire [31:0] lpddr_rdata;

    // Exact 3-state bridge from pano5250_soc.v
    localparam [1:0] L_IDLE = 2'd0;
    localparam [1:0] L_REQ  = 2'd1;
    localparam [1:0] L_WAIT = 2'd2;

    reg [1:0]  l_state     = L_IDLE;
    reg [2:0]  lpddr_tap_r = 3'd4;
    reg        l_req_r     = 1'b0;
    reg        l_we_r      = 1'b0;
    reg [24:2] l_addr_r    = 23'd0;
    reg [31:0] l_wdata_r   = 32'd0;
    reg [3:0]  l_wstrb_r   = 4'd0;
    reg [31:0] l_rdata_r   = 32'd0;
    reg        l_done_r    = 1'b0;

    always @(posedge clk_25) begin
        if (rst) begin
            l_state     <= L_IDLE;
            lpddr_tap_r <= 3'd4;
            l_req_r     <= 1'b0;
            l_we_r      <= 1'b0;
            l_addr_r    <= 23'd0;
            l_wdata_r   <= 32'd0;
            l_wstrb_r   <= 4'd0;
            l_rdata_r   <= 32'd0;
            l_done_r    <= 1'b0;
        end else begin
            if (sel_lpddr_csr && mem_wstrb[0]) begin
                lpddr_tap_r <= mem_wdata[2:0];
            end
            if (l_done_r) begin
                l_done_r <= 1'b0;
            end
            case (l_state)
                L_IDLE: begin
                    if (sel_lpddr && !l_done_r) begin
                        l_we_r    <= bus_we;
                        l_addr_r  <= mem_addr[24:2];
                        l_wdata_r <= mem_wdata;
                        l_wstrb_r <= mem_wstrb;
                        l_req_r   <= 1'b1;
                        l_state   <= L_REQ;
                    end
                end
                L_REQ: begin
                    if (lpddr_ready) begin
                        l_req_r <= 1'b0;
                        l_state <= L_WAIT;
                    end
                end
                L_WAIT: begin
                    if (!l_we_r) begin
                        if (lpddr_rvalid) begin
                            l_rdata_r <= lpddr_rdata;
                            l_done_r  <= 1'b1;
                            l_state   <= L_IDLE;
                        end
                    end else if (lpddr_ready) begin
                        l_done_r <= 1'b1;
                        l_state  <= L_IDLE;
                    end
                end
                default: begin
                    l_req_r <= 1'b0;
                    l_state <= L_IDLE;
                end
            endcase
        end
    end

    assign mem_ready = sel_lpddr ? l_done_r : mem_valid;
    assign mem_rdata = sel_lpddr_csr ? {22'd0, lpddr_ready, lpddr_init_done, 5'd0, lpddr_tap_r}
                                     : l_rdata_r;

    wire        lpddr_ck_p, lpddr_ck_n, lpddr_cke;
    wire        lpddr_ras_n, lpddr_cas_n, lpddr_we_n;
    wire [1:0]  lpddr_ba;
    wire [11:0] lpddr_a;
    wire [3:0]  lpddr_dm;
    wire [31:0] lpddr_dq;
    wire [3:0]  lpddr_dqs;

    lpddr_ctrl #(
        .SIM_FAST_INIT (1),
        .ASYNC_BUS_CLK (0)
    ) dut (
        .clk_25        (clk_25),
        .rst_n         (!rst),
        .clk_100       (clk_100),
        .clk_50        (clk_50),
        .rd_tap        (lpddr_tap_r),
        .mem_init_done (lpddr_init_done),
        .mem_req       (l_req_r),
        .mem_we        (l_we_r),
        .mem_burst     (1'b0),
        .mem_addr      (l_addr_r),
        .mem_wdata     (l_wdata_r),
        .mem_wstrb     (l_wstrb_r),
        .mem_rdata     (lpddr_rdata),
        .mem_rvalid    (lpddr_rvalid),
        .mem_ready     (lpddr_ready),
        .lpddr_ck_p    (lpddr_ck_p),
        .lpddr_ck_n    (lpddr_ck_n),
        .lpddr_cke     (lpddr_cke),
        .lpddr_ras_n   (lpddr_ras_n),
        .lpddr_cas_n   (lpddr_cas_n),
        .lpddr_we_n    (lpddr_we_n),
        .lpddr_ba      (lpddr_ba),
        .lpddr_a       (lpddr_a),
        .lpddr_dm      (lpddr_dm),
        .lpddr_dq      (lpddr_dq),
        .lpddr_dqs     (lpddr_dqs)
    );

    lpddr_model u_dram (
        .lpddr_ck_p  (lpddr_ck_p),
        .lpddr_ck_n  (lpddr_ck_n),
        .lpddr_cke   (lpddr_cke),
        .lpddr_ras_n (lpddr_ras_n),
        .lpddr_cas_n (lpddr_cas_n),
        .lpddr_we_n  (lpddr_we_n),
        .lpddr_ba    (lpddr_ba),
        .lpddr_a     (lpddr_a),
        .lpddr_dm    (lpddr_dm),
        .lpddr_dq    (lpddr_dq),
        .lpddr_dqs   (lpddr_dqs)
    );

    integer pass_cnt = 0;
    integer fail_cnt = 0;

    task cpu_write(input [31:0] addr, input [31:0] data, input [3:0] strb);
        integer t;
        begin
            @(posedge clk_25);
            mem_valid <= 1'b1;
            mem_addr  <= addr;
            mem_wdata <= data;
            mem_wstrb <= strb;
            t = 0;
            @(posedge clk_25);
            while (!mem_ready && t < 400) begin
                @(posedge clk_25);
                t = t + 1;
            end
            if (t >= 400) begin
                $display("FAIL: write timeout at 0x%08x", addr);
                fail_cnt = fail_cnt + 1;
            end
            mem_valid <= 1'b0;
            mem_wstrb <= 4'd0;
        end
    endtask

    task cpu_read(input [31:0] addr, output [31:0] data);
        integer t;
        begin
            @(posedge clk_25);
            mem_valid <= 1'b1;
            mem_addr  <= addr;
            mem_wstrb <= 4'd0;
            t = 0;
            @(posedge clk_25);
            while (!mem_ready && t < 400) begin
                @(posedge clk_25);
                t = t + 1;
            end
            data = mem_rdata;
            if (t >= 400) begin
                $display("FAIL: read timeout at 0x%08x", addr);
                fail_cnt = fail_cnt + 1;
            end
            mem_valid <= 1'b0;
        end
    endtask

    task check_eq(input [31:0] got, input [31:0] exp, input [8*24-1:0] label);
        begin
            if (got === exp) begin
                pass_cnt = pass_cnt + 1;
            end else begin
                $display("FAIL %s: got 0x%08x exp 0x%08x", label, got, exp);
                fail_cnt = fail_cnt + 1;
            end
        end
    endtask

    reg [31:0] rv;
    integer b;

    initial begin
        repeat (16) @(posedge clk_25);
        rst = 1'b0;

        // Wait for JEDEC init via CSR polling
        rv = 32'd0;
        for (b = 0; b < 500 && !rv[8]; b = b + 1) begin
            cpu_read(32'h2000_7000, rv);
        end
        if (!rv[8]) begin
            $display("FAIL: LPDDR init_done never asserted (csr=0x%08x)", rv);
            $finish;
        end
        check_eq(rv[2:0], 3'd4, "default_tap");

        // Write/read CSR tap
        cpu_write(32'h2000_7000, 32'h0000_0003, 4'b0001);
        cpu_read(32'h2000_7000, rv);
        check_eq(rv[2:0], 3'd3, "set_tap_3");
        cpu_write(32'h2000_7000, 32'h0000_0004, 4'b0001);

        // Word writes/reads across all 4 banks
        for (b = 0; b < 4; b = b + 1) begin
            cpu_write(32'h4000_0020 + (b << 23), 32'hA55A_0001 ^ (b << 16), 4'b1111);
        end
        for (b = 0; b < 4; b = b + 1) begin
            cpu_read(32'h4000_0020 + (b << 23), rv);
            check_eq(rv, 32'hA55A_0001 ^ (b << 16), "bank_rw");
        end

        // Byte and halfword strobes
        cpu_write(32'h4000_0040, 32'h1122_3344, 4'b1111);
        cpu_write(32'h4000_0040, 32'h0000_00AA, 4'b0001);
        cpu_read(32'h4000_0040, rv);
        check_eq(rv, 32'h1122_33AA, "strb_b0");

        cpu_write(32'h4000_0040, 32'h00BB_0000, 4'b0100);
        cpu_read(32'h4000_0040, rv);
        check_eq(rv, 32'h11BB_33AA, "strb_b2");

        cpu_write(32'h4000_0040, 32'hCCDD_0000, 4'b1100);
        cpu_read(32'h4000_0040, rv);
        check_eq(rv, 32'hCCDD_33AA, "strb_hi16");

        // Back-to-back writes & reads
        cpu_write(32'h4000_0044, 32'hDEAD_BEEF, 4'b1111);
        cpu_write(32'h4000_0048, 32'hCAFE_BABE, 4'b1111);
        cpu_read(32'h4000_0044, rv);
        check_eq(rv, 32'hDEAD_BEEF, "b2b_0");
        cpu_read(32'h4000_0048, rv);
        check_eq(rv, 32'hCAFE_BABE, "b2b_1");

        if (fail_cnt == 0)
            $display("PASS: tb_pano5250_g1_lpddr (%0d checks passed)", pass_cnt);
        else
            $display("FAIL: tb_pano5250_g1_lpddr (%0d passed, %0d failed)", pass_cnt, fail_cnt);
        $finish;
    end

endmodule
