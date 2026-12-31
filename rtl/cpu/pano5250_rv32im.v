// SPDX-License-Identifier: MIT
// Pano5250 — Clean-room multi-cycle RV32IM processor core
//
// Supports full RV32I base integer ISA plus RV32M (MUL, MULH, MULHSU, MULHU,
// DIV, DIVU, REM, REMU) using iterative 32-step arithmetic for compact FPGA size.

module pano5250_rv32im #(
    parameter [31:0] RESET_PC = 32'h0000_0000
) (
    input  wire        clk,
    input  wire        rst,

    // Simple 32-bit valid/ready memory bus
    output reg         mem_valid,
    output reg  [31:0] mem_addr,
    output reg  [31:0] mem_wdata,
    output reg  [3:0]  mem_wstrb,
    input  wire [31:0] mem_rdata,
    input  wire        mem_ready,

    // Diagnostic status
    output reg         halted,
    output wire [31:0] dbg_pc
);

    localparam [2:0] S_FETCH = 3'd0;
    localparam [2:0] S_EXEC  = 3'd1;
    localparam [2:0] S_MEM   = 3'd2;
    localparam [2:0] S_MUL   = 3'd3;
    localparam [2:0] S_DIV   = 3'd4;
    localparam [2:0] S_HALT  = 3'd5;

    reg [2:0]  state;
    reg [31:0] pc;
    reg [31:0] ir;
    reg [31:0] regs [0:31];

    assign dbg_pc = pc;

    // Instruction decode fields
    wire [6:0] opcode = ir[6:0];
    wire [4:0] rd     = ir[11:7];
    wire [2:0] funct3 = ir[14:12];
    wire [4:0] rs1    = ir[19:15];
    wire [4:0] rs2    = ir[24:20];
    wire [6:0] funct7 = ir[31:25];

    wire [31:0] imm_i = {{20{ir[31]}}, ir[31:20]};
    wire [31:0] imm_s = {{20{ir[31]}}, ir[31:25], ir[11:7]};
    wire [31:0] imm_b = {{19{ir[31]}}, ir[31], ir[7], ir[30:25], ir[11:8], 1'b0};
    wire [31:0] imm_u = {ir[31:12], 12'b0};
    wire [31:0] imm_j = {{11{ir[31]}}, ir[31], ir[19:12], ir[20], ir[30:21], 1'b0};

    wire [31:0] rv1 = (rs1 == 5'd0) ? 32'd0 : regs[rs1];
    wire [31:0] rv2 = (rs2 == 5'd0) ? 32'd0 : regs[rs2];

    // ALU helpers
    wire is_r_type  = (opcode == 7'b0110011);
    wire is_m_ext   = is_r_type && (funct7 == 7'b0000001);
    wire [31:0] op_b = is_r_type ? rv2 : imm_i;
    wire sub_en     = is_r_type && funct7[5];
    wire arith_sh   = funct7[5];
    wire [4:0] shamt = op_b[4:0];

    wire signed [31:0] sra_res = $signed(rv1) >>> shamt;

    reg [31:0] alu_res;
    always @(*) begin
        case (funct3)
            3'b000: alu_res = sub_en ? (rv1 - op_b) : (rv1 + op_b);
            3'b001: alu_res = rv1 << shamt;
            3'b010: alu_res = ($signed(rv1) < $signed(op_b)) ? 32'd1 : 32'd0;
            3'b011: alu_res = (rv1 < op_b) ? 32'd1 : 32'd0;
            3'b100: alu_res = rv1 ^ op_b;
            3'b101: alu_res = arith_sh ? $unsigned(sra_res) : (rv1 >> shamt);
            3'b110: alu_res = rv1 | op_b;
            3'b111: alu_res = rv1 & op_b;
            default: alu_res = 32'd0;
        endcase
    end

    // Branch condition
    reg br_take;
    always @(*) begin
        case (funct3)
            3'b000: br_take = (rv1 == rv2);
            3'b001: br_take = (rv1 != rv2);
            3'b100: br_take = ($signed(rv1) < $signed(rv2));
            3'b101: br_take = ($signed(rv1) >= $signed(rv2));
            3'b110: br_take = (rv1 < rv2);
            3'b111: br_take = (rv1 >= rv2);
            default: br_take = 1'b0;
        endcase
    end

    // Load/store address & lane formatting
    wire [31:0] eff_addr  = (opcode == 7'b0100011) ? (rv1 + imm_s) : (rv1 + imm_i);
    wire [1:0]  mem_off   = mem_addr[1:0];
    wire [31:0] ld_shift  = mem_rdata >> {mem_off, 3'b000};
    reg  [31:0] ld_val;
    always @(*) begin
        case (funct3)
            3'b000: ld_val = {{24{ld_shift[7]}}, ld_shift[7:0]};   // LB
            3'b001: ld_val = {{16{ld_shift[15]}}, ld_shift[15:0]}; // LH
            3'b010: ld_val = mem_rdata;                            // LW
            3'b100: ld_val = {24'd0, ld_shift[7:0]};               // LBU
            3'b101: ld_val = {16'd0, ld_shift[15:0]};              // LHU
            default: ld_val = mem_rdata;
        endcase
    end

    // Iterative MUL/DIV registers
    reg [5:0]  md_cnt;
    reg [63:0] md_acc;
    reg [31:0] md_op_b;
    reg        md_neg_q;
    reg        md_neg_r;
    reg [4:0]  md_rd;
    reg [2:0]  md_fn3;
    reg        mem_is_store;
    reg [2:0]  mem_fn3;
    reg [4:0]  mem_rd;

    // Unsigned multiply step (with carry out of add into bit 63)
    wire [32:0] mul_add_c   = {1'b0, md_acc[63:32]} + (md_acc[0] ? {1'b0, md_op_b} : 33'd0);
    wire [63:0] mul_step    = {mul_add_c[32:0], md_acc[31:1]};
    wire [63:0] mul_signed  = md_neg_q ? (~mul_step + 64'd1) : mul_step;

    // Restoring division step (33-bit trial remainder)
    wire [32:0] div_rem_sh  = md_acc[63:31];
    wire [32:0] div_sub     = div_rem_sh - {1'b0, md_op_b};
    wire        div_ge      = !div_sub[32];
    wire [63:0] div_step    = div_ge ? {div_sub[31:0], md_acc[30:0], 1'b1}
                                     : {div_rem_sh[31:0], md_acc[30:0], 1'b0};
    wire [31:0] div_q_final = md_neg_q ? (~div_step[31:0] + 32'd1) : div_step[31:0];
    wire [31:0] div_r_final = md_neg_r ? (~div_step[63:32] + 32'd1) : div_step[63:32];

    // Combinational sign/magnitude prep for M-ext
    wire mul_a_sig = (funct3 == 3'b001) || (funct3 == 3'b010);
    wire mul_b_sig = (funct3 == 3'b001);
    wire [31:0] mul_abs_a = (mul_a_sig && rv1[31]) ? (~rv1 + 32'd1) : rv1;
    wire [31:0] mul_abs_b = (mul_b_sig && rv2[31]) ? (~rv2 + 32'd1) : rv2;
    wire div_sig   = ~funct3[0];
    wire [31:0] div_abs_a = (div_sig && rv1[31]) ? (~rv1 + 32'd1) : rv1;
    wire [31:0] div_abs_b = (div_sig && rv2[31]) ? (~rv2 + 32'd1) : rv2;

    wire _unused_ok = |ld_shift[31:16];

    integer ri;

    always @(posedge clk) begin
        if (rst) begin
            state        <= S_FETCH;
            pc           <= RESET_PC;
            ir           <= 32'h0000_0013; // NOP
            mem_valid    <= 1'b0;
            mem_addr     <= RESET_PC;
            mem_wdata    <= 32'd0;
            mem_wstrb    <= 4'd0;
            halted       <= 1'b0;
            md_cnt       <= 6'd0;
            md_acc       <= 64'd0;
            md_op_b      <= 32'd0;
            md_neg_q     <= 1'b0;
            md_neg_r     <= 1'b0;
            md_rd        <= 5'd0;
            md_fn3       <= 3'd0;
            mem_is_store <= 1'b0;
            mem_fn3      <= 3'd0;
            mem_rd       <= 5'd0;
            for (ri = 0; ri < 32; ri = ri + 1)
                regs[ri] <= 32'd0;
        end else begin
            case (state)
                S_FETCH: begin
                    mem_valid <= 1'b1;
                    mem_addr  <= {pc[31:2], 2'b00};
                    mem_wstrb <= 4'd0;
                    if (mem_valid && mem_ready) begin
                        ir        <= mem_rdata;
                        mem_valid <= 1'b0;
                        state     <= S_EXEC;
                    end
                end

                S_EXEC: begin
                    case (opcode)
                        7'b0110111: begin // LUI
                            if (rd != 5'd0) regs[rd] <= imm_u;
                            pc    <= pc + 32'd4;
                            state <= S_FETCH;
                        end
                        7'b0010111: begin // AUIPC
                            if (rd != 5'd0) regs[rd] <= pc + imm_u;
                            pc    <= pc + 32'd4;
                            state <= S_FETCH;
                        end
                        7'b1101111: begin // JAL
                            if (rd != 5'd0) regs[rd] <= pc + 32'd4;
                            pc    <= pc + imm_j;
                            state <= S_FETCH;
                        end
                        7'b1100111: begin // JALR
                            if (rd != 5'd0) regs[rd] <= pc + 32'd4;
                            pc    <= (rv1 + imm_i) & 32'hFFFF_FFFE;
                            state <= S_FETCH;
                        end
                        7'b1100011: begin // BRANCH
                            pc    <= br_take ? (pc + imm_b) : (pc + 32'd4);
                            state <= S_FETCH;
                        end
                        7'b0000011: begin // LOAD
                            mem_valid    <= 1'b1;
                            mem_addr     <= eff_addr;
                            mem_wstrb    <= 4'd0;
                            mem_is_store <= 1'b0;
                            mem_fn3      <= funct3;
                            mem_rd       <= rd;
                            state        <= S_MEM;
                        end
                        7'b0100011: begin // STORE
                            mem_valid    <= 1'b1;
                            mem_addr     <= eff_addr;
                            mem_is_store <= 1'b1;
                            mem_fn3      <= funct3;
                            mem_rd       <= 5'd0;
                            case (funct3)
                                3'b000: begin // SB
                                    mem_wdata <= {4{rv2[7:0]}};
                                    mem_wstrb <= 4'b0001 << eff_addr[1:0];
                                end
                                3'b001: begin // SH
                                    mem_wdata <= {2{rv2[15:0]}};
                                    mem_wstrb <= eff_addr[1] ? 4'b1100 : 4'b0011;
                                end
                                default: begin // SW
                                    mem_wdata <= rv2;
                                    mem_wstrb <= 4'b1111;
                                end
                            endcase
                            state <= S_MEM;
                        end
                        7'b0010011: begin // OP-IMM
                            if (rd != 5'd0) regs[rd] <= alu_res;
                            pc    <= pc + 32'd4;
                            state <= S_FETCH;
                        end
                        7'b0110011: begin // OP / M-ext
                            if (is_m_ext) begin
                                md_rd  <= rd;
                                md_fn3 <= funct3;
                                md_cnt <= 6'd0;
                                if (!funct3[2]) begin
                                    // MUL, MULH, MULHSU, MULHU
                                    md_neg_q <= (mul_a_sig && rv1[31]) ^ (mul_b_sig && rv2[31]);
                                    md_acc   <= {32'd0, mul_abs_a};
                                    md_op_b  <= mul_abs_b;
                                    state    <= S_MUL;
                                end else begin
                                    // DIV, DIVU, REM, REMU
                                    if (rv2 == 32'd0) begin
                                        if (rd != 5'd0)
                                            regs[rd] <= funct3[1] ? rv1 : 32'hFFFF_FFFF;
                                        pc    <= pc + 32'd4;
                                        state <= S_FETCH;
                                    end else if (div_sig && (rv1 == 32'h8000_0000) && (rv2 == 32'hFFFF_FFFF)) begin
                                        if (rd != 5'd0)
                                            regs[rd] <= funct3[1] ? 32'd0 : 32'h8000_0000;
                                        pc    <= pc + 32'd4;
                                        state <= S_FETCH;
                                    end else begin
                                        md_neg_q <= (div_sig && rv1[31]) ^ (div_sig && rv2[31]);
                                        md_neg_r <= (div_sig && rv1[31]);
                                        md_op_b  <= div_abs_b;
                                        md_acc   <= {32'd0, div_abs_a};
                                        state    <= S_DIV;
                                    end
                                end
                            end else begin
                                if (rd != 5'd0) regs[rd] <= alu_res;
                                pc    <= pc + 32'd4;
                                state <= S_FETCH;
                            end
                        end
                        7'b0001111: begin // FENCE (NOP)
                            pc    <= pc + 32'd4;
                            state <= S_FETCH;
                        end
                        7'b1110011: begin // SYSTEM (ECALL/EBREAK halt)
                            if (funct3 == 3'b000) begin
                                halted <= 1'b1;
                                state  <= S_HALT;
                            end else begin
                                // Minimal CSR reads return 0 safely
                                if (rd != 5'd0) regs[rd] <= 32'd0;
                                pc    <= pc + 32'd4;
                                state <= S_FETCH;
                            end
                        end
                        default: begin
                            halted <= 1'b1;
                            state  <= S_HALT;
                        end
                    endcase
                end

                S_MEM: begin
                    if (mem_valid && mem_ready) begin
                        if (!mem_is_store && (mem_rd != 5'd0)) begin
                            // Re-decode load format using latched mem_fn3
                            case (mem_fn3)
                                3'b000: regs[mem_rd] <= {{24{ld_shift[7]}}, ld_shift[7:0]};
                                3'b001: regs[mem_rd] <= {{16{ld_shift[15]}}, ld_shift[15:0]};
                                3'b010: regs[mem_rd] <= mem_rdata;
                                3'b100: regs[mem_rd] <= {24'd0, ld_shift[7:0]};
                                3'b101: regs[mem_rd] <= {16'd0, ld_shift[15:0]};
                                default: regs[mem_rd] <= ld_val;
                            endcase
                        end
                        mem_valid <= 1'b0;
                        mem_wstrb <= 4'd0;
                        pc        <= pc + 32'd4;
                        state     <= S_FETCH;
                    end
                end

                S_MUL: begin
                    md_acc <= mul_step;
                    if (md_cnt == 6'd31) begin
                        if (md_rd != 5'd0) begin
                            if (md_fn3 == 3'b000)
                                regs[md_rd] <= mul_signed[31:0];
                            else
                                regs[md_rd] <= mul_signed[63:32];
                        end
                        pc    <= pc + 32'd4;
                        state <= S_FETCH;
                    end else begin
                        md_cnt <= md_cnt + 6'd1;
                    end
                end

                S_DIV: begin
                    md_acc <= div_step;
                    if (md_cnt == 6'd31) begin
                        if (md_rd != 5'd0) begin
                            regs[md_rd] <= md_fn3[1] ? div_r_final : div_q_final;
                        end
                        pc    <= pc + 32'd4;
                        state <= S_FETCH;
                    end else begin
                        md_cnt <= md_cnt + 6'd1;
                    end
                end

                S_HALT: begin
                    mem_valid <= 1'b0;
                end

                default: state <= S_HALT;
            endcase
        end
    end

endmodule
