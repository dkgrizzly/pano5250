// SPDX-License-Identifier: MIT
// Pano5250 — MMIO wrapper for AES-128 and SHA-256 hardware accelerators
//
// Register map (base 0x2000_5000):
//   +0x00..0x0C  AES_KEY[0..3]
//   +0x10..0x1C  AES_IN[0..3]
//   +0x20..0x2C  AES_OUT[0..3] (RO)
//   +0x30        AES_CTRL [0]=start (W1S), [1]=busy (RO), [2]=done (RO)
//   +0x40..0x7C  SHA_MSG[0..15]
//   +0x80..0x9C  SHA_HASH[0..7] (RO)
//   +0xA0        SHA_CTRL [0]=start (W1S), [1]=init_iv, [2]=busy (RO), [3]=done (RO)

module pano5250_crypto_mmio (
    input  wire        clk,
    input  wire        rst,

    input  wire        sel,
    input  wire [7:0]  addr,
    input  wire        we,
    input  wire [31:0] wdata,
    output reg  [31:0] rdata
);

    reg [31:0] aes_key [0:3];
    reg [31:0] aes_in  [0:3];
    reg        aes_start;
    reg        aes_done_sticky;
    wire       aes_busy, aes_done;
    wire [127:0] aes_out;

    reg [31:0] sha_msg [0:15];
    reg        sha_start;
    reg        sha_init_iv;
    reg        sha_done_sticky;
    wire       sha_busy, sha_done;
    wire [255:0] sha_hash;

    wire _unused_ok = |addr[1:0];

    pano5250_aes128 u_aes (
        .clk       (clk),
        .rst       (rst),
        .start     (aes_start),
        .key_in    ({aes_key[0], aes_key[1], aes_key[2], aes_key[3]}),
        .block_in  ({aes_in[0], aes_in[1], aes_in[2], aes_in[3]}),
        .busy      (aes_busy),
        .done      (aes_done),
        .block_out (aes_out)
    );

    pano5250_sha256 u_sha (
        .clk      (clk),
        .rst      (rst),
        .start    (sha_start),
        .init_iv  (sha_init_iv),
        .block_in ({sha_msg[0],  sha_msg[1],  sha_msg[2],  sha_msg[3],
                    sha_msg[4],  sha_msg[5],  sha_msg[6],  sha_msg[7],
                    sha_msg[8],  sha_msg[9],  sha_msg[10], sha_msg[11],
                    sha_msg[12], sha_msg[13], sha_msg[14], sha_msg[15]}),
        .busy     (sha_busy),
        .done     (sha_done),
        .hash_out (sha_hash)
    );

    integer i;
    wire [5:0] woff = addr[7:2];

    always @(posedge clk) begin
        if (rst) begin
            aes_start       <= 1'b0;
            aes_done_sticky <= 1'b0;
            sha_start       <= 1'b0;
            sha_init_iv     <= 1'b1;
            sha_done_sticky <= 1'b0;
            for (i = 0; i < 4; i = i + 1) begin
                aes_key[i] <= 32'd0;
                aes_in[i]  <= 32'd0;
            end
            for (i = 0; i < 16; i = i + 1) sha_msg[i] <= 32'd0;
        end else begin
            aes_start <= 1'b0;
            sha_start <= 1'b0;
            if (aes_done) aes_done_sticky <= 1'b1;
            if (sha_done) sha_done_sticky <= 1'b1;

            if (sel && we) begin
                if (woff < 6'd4) aes_key[woff[1:0]] <= wdata;
                else if (woff >= 6'd4 && woff < 6'd8) aes_in[woff[1:0]] <= wdata;
                else if (woff == 6'd12) begin
                    if (wdata[0]) begin
                        aes_start       <= 1'b1;
                        aes_done_sticky <= 1'b0;
                    end
                end else if (woff >= 6'd16 && woff < 6'd32) begin
                    sha_msg[woff[3:0]] <= wdata;
                end else if (woff == 6'd40) begin
                    sha_init_iv <= wdata[1];
                    if (wdata[0]) begin
                        sha_start       <= 1'b1;
                        sha_done_sticky <= 1'b0;
                    end
                end
            end
        end
    end

    always @(*) begin
        rdata = 32'd0;
        if (woff >= 6'd8 && woff < 6'd12) begin
            case (woff[1:0])
                2'd0: rdata = aes_out[127:96];
                2'd1: rdata = aes_out[95:64];
                2'd2: rdata = aes_out[63:32];
                2'd3: rdata = aes_out[31:0];
            endcase
        end else if (woff == 6'd12) begin
            rdata = {29'd0, aes_done_sticky, aes_busy, 1'b0};
        end else if (woff >= 6'd32 && woff < 6'd40) begin
            case (woff[2:0])
                3'd0: rdata = sha_hash[255:224];
                3'd1: rdata = sha_hash[223:192];
                3'd2: rdata = sha_hash[191:160];
                3'd3: rdata = sha_hash[159:128];
                3'd4: rdata = sha_hash[127:96];
                3'd5: rdata = sha_hash[95:64];
                3'd6: rdata = sha_hash[63:32];
                3'd7: rdata = sha_hash[31:0];
            endcase
        end else if (woff == 6'd40) begin
            rdata = {28'd0, sha_done_sticky, sha_busy, sha_init_iv, 1'b0};
        end
    end

endmodule
