// SPDX-License-Identifier: MIT
// Pano5250 — M7 NIST crypto testbench (FIPS-197 AES-128 & FIPS-180-4 SHA-256)

`timescale 1ns/1ps

module tb_pano5250_m7_crypto;

    reg clk = 1'b0;
    always #5 clk = ~clk;
    reg rst = 1'b1;

    reg          aes_start = 1'b0;
    reg  [127:0] aes_key = 128'd0;
    reg  [127:0] aes_pt  = 128'd0;
    wire         aes_busy, aes_done;
    wire [127:0] aes_ct;

    pano5250_aes128 u_aes (
        .clk       (clk),
        .rst       (rst),
        .start     (aes_start),
        .key_in    (aes_key),
        .block_in  (aes_pt),
        .busy      (aes_busy),
        .done      (aes_done),
        .block_out (aes_ct)
    );

    reg          sha_start = 1'b0;
    reg          sha_init  = 1'b1;
    reg  [511:0] sha_blk   = 512'd0;
    wire         sha_busy, sha_done;
    wire [255:0] sha_hash;

    pano5250_sha256 u_sha (
        .clk      (clk),
        .rst      (rst),
        .start    (sha_start),
        .init_iv  (sha_init),
        .block_in (sha_blk),
        .busy     (sha_busy),
        .done     (sha_done),
        .hash_out (sha_hash)
    );

    integer pass_cnt = 0;
    integer fail_cnt = 0;

    initial begin
        repeat (5) @(posedge clk);
        rst = 1'b0;

        // 1. NIST FIPS-197 Appendix B AES-128 vector
        @(negedge clk);
        aes_key   = 128'h2b7e1516_28aed2a6_abf71588_09cf4f3c;
        aes_pt    = 128'h3243f6a8_885a308d_313198a2_e0370734;
        aes_start = 1'b1;
        @(posedge clk);
        @(negedge clk);
        aes_start = 1'b0;
        wait (aes_done === 1'b1);
        @(posedge clk);
        if (aes_ct === 128'h3925841d_02dc09fb_dc118597_196a0b32)
            pass_cnt = pass_cnt + 1;
        else begin
            $display("FAIL [AES-128 FIPS-197]: got %032h", aes_ct);
            fail_cnt = fail_cnt + 1;
        end

        // 2. NIST FIPS-180-4 SHA-256("")
        @(negedge clk);
        sha_blk   = {8'h80, 504'd0};
        sha_init  = 1'b1;
        sha_start = 1'b1;
        @(posedge clk);
        @(negedge clk);
        sha_start = 1'b0;
        wait (sha_done === 1'b1);
        @(posedge clk);
        if (sha_hash === 256'he3b0c442_98fc1c14_9afbf4c8_996fb924_27ae41e4_649b934c_a495991b_7852b855)
            pass_cnt = pass_cnt + 1;
        else begin
            $display("FAIL [SHA-256 empty]: got %064h", sha_hash);
            fail_cnt = fail_cnt + 1;
        end

        // 3. NIST FIPS-180-4 SHA-256("abc")
        @(negedge clk);
        sha_blk   = {24'h616263, 8'h80, 416'd0, 64'd24};
        sha_init  = 1'b1;
        sha_start = 1'b1;
        @(posedge clk);
        @(negedge clk);
        sha_start = 1'b0;
        wait (sha_done === 1'b1);
        @(posedge clk);
        if (sha_hash === 256'hba7816bf_8f01cfea_414140de_5dae2223_b00361a3_96177a9c_b410ff61_f20015ad)
            pass_cnt = pass_cnt + 1;
        else begin
            $display("FAIL [SHA-256 abc]: got %064h", sha_hash);
            fail_cnt = fail_cnt + 1;
        end

        $display("=============================================");
        $display("Pano5250 M7 Crypto Testbench: %0d PASS, %0d FAIL", pass_cnt, fail_cnt);
        $display("=============================================");
        if (fail_cnt != 0) $fatal(1, "M7 crypto testbench failed");
        $finish;
    end

endmodule
