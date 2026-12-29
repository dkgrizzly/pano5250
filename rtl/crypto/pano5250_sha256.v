// SPDX-License-Identifier: MIT
// Pano5250 — Clean-room iterative SHA-256 compression engine (FIPS-180-4)

module pano5250_sha256 (
    input  wire         clk,
    input  wire         rst,
    input  wire         start,     // 1-cycle start pulse
    input  wire         init_iv,   // 1: reset hash to FIPS-180-4 IV, 0: chain
    input  wire [511:0] block_in,
    output reg          busy,
    output reg          done,
    output wire [255:0] hash_out
);

    function [31:0] rotr;
        input [31:0] x;
        input [4:0]  n;
        begin
            rotr = (x >> n) | (x << (6'd32 - {1'b0, n}));
        end
    endfunction

    function [31:0] k_const;
        input [5:0] t;
        begin
            case (t)
                6'd0:  k_const=32'h428a2f98; 6'd1:  k_const=32'h71374491;
                6'd2:  k_const=32'hb5c0fbcf; 6'd3:  k_const=32'he9b5dba5;
                6'd4:  k_const=32'h3956c25b; 6'd5:  k_const=32'h59f111f1;
                6'd6:  k_const=32'h923f82a4; 6'd7:  k_const=32'hab1c5ed5;
                6'd8:  k_const=32'hd807aa98; 6'd9:  k_const=32'h12835b01;
                6'd10: k_const=32'h243185be; 6'd11: k_const=32'h550c7dc3;
                6'd12: k_const=32'h72be5d74; 6'd13: k_const=32'h80deb1fe;
                6'd14: k_const=32'h9bdc06a7; 6'd15: k_const=32'hc19bf174;
                6'd16: k_const=32'he49b69c1; 6'd17: k_const=32'hefbe4786;
                6'd18: k_const=32'h0fc19dc6; 6'd19: k_const=32'h240ca1cc;
                6'd20: k_const=32'h2de92c6f; 6'd21: k_const=32'h4a7484aa;
                6'd22: k_const=32'h5cb0a9dc; 6'd23: k_const=32'h76f988da;
                6'd24: k_const=32'h983e5152; 6'd25: k_const=32'ha831c66d;
                6'd26: k_const=32'hb00327c8; 6'd27: k_const=32'hbf597fc7;
                6'd28: k_const=32'hc6e00bf3; 6'd29: k_const=32'hd5a79147;
                6'd30: k_const=32'h06ca6351; 6'd31: k_const=32'h14292967;
                6'd32: k_const=32'h27b70a85; 6'd33: k_const=32'h2e1b2138;
                6'd34: k_const=32'h4d2c6dfc; 6'd35: k_const=32'h53380d13;
                6'd36: k_const=32'h650a7354; 6'd37: k_const=32'h766a0abb;
                6'd38: k_const=32'h81c2c92e; 6'd39: k_const=32'h92722c85;
                6'd40: k_const=32'ha2bfe8a1; 6'd41: k_const=32'ha81a664b;
                6'd42: k_const=32'hc24b8b70; 6'd43: k_const=32'hc76c51a3;
                6'd44: k_const=32'hd192e819; 6'd45: k_const=32'hd6990624;
                6'd46: k_const=32'hf40e3585; 6'd47: k_const=32'h106aa070;
                6'd48: k_const=32'h19a4c116; 6'd49: k_const=32'h1e376c08;
                6'd50: k_const=32'h2748774c; 6'd51: k_const=32'h34b0bcb5;
                6'd52: k_const=32'h391c0cb3; 6'd53: k_const=32'h4ed8aa4a;
                6'd54: k_const=32'h5b9cca4f; 6'd55: k_const=32'h682e6ff3;
                6'd56: k_const=32'h748f82ee; 6'd57: k_const=32'h78a5636f;
                6'd58: k_const=32'h84c87814; 6'd59: k_const=32'h8cc70208;
                6'd60: k_const=32'h90befffa; 6'd61: k_const=32'ha4506ceb;
                6'd62: k_const=32'hbef9a3f7; 6'd63: k_const=32'hc67178f2;
                default: k_const=32'd0;
            endcase
        end
    endfunction

    reg [31:0] H0, H1, H2, H3, H4, H5, H6, H7;
    reg [31:0] a, b, c, d, e, f, g, h;
    reg [31:0] w [0:15];
    reg [5:0]  t;

    assign hash_out = {H0, H1, H2, H3, H4, H5, H6, H7};

    // Combinational round & schedule math
    wire [31:0] s0_w = rotr(w[1], 5'd7)  ^ rotr(w[1], 5'd18) ^ (w[1] >> 3);
    wire [31:0] s1_w = rotr(w[14], 5'd17) ^ rotr(w[14], 5'd19) ^ (w[14] >> 10);
    wire [31:0] w_next = w[0] + s0_w + w[9] + s1_w;

    wire [31:0] S1 = rotr(e, 5'd6) ^ rotr(e, 5'd11) ^ rotr(e, 5'd25);
    wire [31:0] ch = (e & f) ^ ((~e) & g);
    wire [31:0] t1 = h + S1 + ch + k_const(t) + w[0];
    wire [31:0] S0 = rotr(a, 5'd2) ^ rotr(a, 5'd13) ^ rotr(a, 5'd22);
    wire [31:0] maj = (a & b) ^ (a & c) ^ (b & c);
    wire [31:0] t2 = S0 + maj;

    wire [31:0] na = t1 + t2;
    wire [31:0] nb = a;
    wire [31:0] nc = b;
    wire [31:0] nd = c;
    wire [31:0] ne = d + t1;
    wire [31:0] nf = e;
    wire [31:0] ng = f;
    wire [31:0] nh = g;

    integer i;

    always @(posedge clk) begin
        if (rst) begin
            busy <= 1'b0; done <= 1'b0; t <= 6'd0;
            H0 <= 32'h6a09e667; H1 <= 32'hbb67ae85;
            H2 <= 32'h3c6ef372; H3 <= 32'ha54ff53a;
            H4 <= 32'h510e527f; H5 <= 32'h9b05688c;
            H6 <= 32'h1f83d9ab; H7 <= 32'h5be0cd19;
            a <= 32'd0; b <= 32'd0; c <= 32'd0; d <= 32'd0;
            e <= 32'd0; f <= 32'd0; g <= 32'd0; h <= 32'd0;
            for (i = 0; i < 16; i = i + 1) w[i] <= 32'd0;
        end else begin
            done <= 1'b0;
            if (start && !busy) begin
                if (init_iv) begin
                    H0 <= 32'h6a09e667; H1 <= 32'hbb67ae85;
                    H2 <= 32'h3c6ef372; H3 <= 32'ha54ff53a;
                    H4 <= 32'h510e527f; H5 <= 32'h9b05688c;
                    H6 <= 32'h1f83d9ab; H7 <= 32'h5be0cd19;
                    a <= 32'h6a09e667; b <= 32'hbb67ae85;
                    c <= 32'h3c6ef372; d <= 32'ha54ff53a;
                    e <= 32'h510e527f; f <= 32'h9b05688c;
                    g <= 32'h1f83d9ab; h <= 32'h5be0cd19;
                end else begin
                    a <= H0; b <= H1; c <= H2; d <= H3;
                    e <= H4; f <= H5; g <= H6; h <= H7;
                end
                w[0]  <= block_in[511:480]; w[1]  <= block_in[479:448];
                w[2]  <= block_in[447:416]; w[3]  <= block_in[415:384];
                w[4]  <= block_in[383:352]; w[5]  <= block_in[351:320];
                w[6]  <= block_in[319:288]; w[7]  <= block_in[287:256];
                w[8]  <= block_in[255:224]; w[9]  <= block_in[223:192];
                w[10] <= block_in[191:160]; w[11] <= block_in[159:128];
                w[12] <= block_in[127:96];  w[13] <= block_in[95:64];
                w[14] <= block_in[63:32];   w[15] <= block_in[31:0];
                t    <= 6'd0;
                busy <= 1'b1;
            end else if (busy) begin
                a <= na; b <= nb; c <= nc; d <= nd;
                e <= ne; f <= nf; g <= ng; h <= nh;
                for (i = 0; i < 15; i = i + 1) w[i] <= w[i + 1];
                w[15] <= w_next;

                if (t == 6'd63) begin
                    H0 <= H0 + na; H1 <= H1 + nb; H2 <= H2 + nc; H3 <= H3 + nd;
                    H4 <= H4 + ne; H5 <= H5 + nf; H6 <= H6 + ng; H7 <= H7 + nh;
                    busy <= 1'b0;
                    done <= 1'b1;
                end else begin
                    t <= t + 6'd1;
                end
            end
        end
    end

endmodule
