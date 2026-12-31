// SPDX-License-Identifier: MIT
// Pano5250 — Simulation and Verilator lint stubs for Xilinx Spartan-6 primitives

/* verilator lint_off DECLFILENAME */
/* verilator lint_off UNUSEDPARAM */
module IBUFG (input wire I, output wire O);
    assign O = I;
endmodule

module BUFG (input wire I, output wire O);
    assign O = I;
endmodule

module PLL_BASE #(
    parameter BANDWIDTH          = "OPTIMIZED",
    parameter CLK_FEEDBACK       = "CLKFBOUT",
    parameter COMPENSATION       = "INTERNAL",
    parameter DIVCLK_DIVIDE      = 1,
    parameter CLKFBOUT_MULT      = 1,
    parameter CLKFBOUT_PHASE     = 0.0,
    parameter CLKOUT0_DIVIDE     = 1,
    parameter CLKOUT0_PHASE      = 0.0,
    parameter CLKOUT0_DUTY_CYCLE = 0.5,
    parameter CLKOUT1_DIVIDE     = 1,
    parameter CLKOUT1_PHASE      = 0.0,
    parameter CLKOUT1_DUTY_CYCLE = 0.5,
    parameter CLKOUT2_DIVIDE     = 1,
    parameter CLKOUT2_PHASE      = 0.0,
    parameter CLKOUT2_DUTY_CYCLE = 0.5,
    parameter CLKOUT3_DIVIDE     = 1,
    parameter CLKOUT3_PHASE      = 0.0,
    parameter CLKOUT3_DUTY_CYCLE = 0.5,
    parameter CLKOUT4_DIVIDE     = 1,
    parameter CLKOUT4_PHASE      = 0.0,
    parameter CLKOUT4_DUTY_CYCLE = 0.5,
    parameter CLKOUT5_DIVIDE     = 1,
    parameter CLKOUT5_PHASE      = 0.0,
    parameter CLKOUT5_DUTY_CYCLE = 0.5,
    parameter CLKIN_PERIOD       = 10.0,
    parameter REF_JITTER         = 0.01
) (
    input  wire CLKIN,
    input  wire CLKFBIN,
    input  wire RST,
    output wire CLKFBOUT,
    output wire CLKOUT0,
    output wire CLKOUT1,
    output wire CLKOUT2,
    output wire CLKOUT3,
    output wire CLKOUT4,
    output wire CLKOUT5,
    output wire LOCKED
);
    wire _unused = CLKFBIN | RST;
    assign CLKFBOUT = CLKIN;
    assign CLKOUT0  = CLKIN;
    assign CLKOUT1  = ~CLKIN;
    assign CLKOUT2  = CLKIN;
    assign CLKOUT3  = CLKIN;
    assign CLKOUT4  = ~CLKIN;
    assign CLKOUT5  = CLKIN;
    assign LOCKED   = 1'b1;
endmodule

module ODDR2 #(
    parameter DDR_ALIGNMENT = "C0",
    parameter INIT          = 1'b0,
    parameter SRTYPE        = "SYNC"
) (
    output wire Q,
    input  wire C0,
    input  wire C1,
    input  wire CE,
    input  wire D0,
    input  wire D1,
    input  wire R,
    input  wire S
);
    wire _unused = C1 | CE | D1 | R | S;
    assign Q = C0 ? D0 : D1;
endmodule

module IOBUF (
    input  wire I,
    output wire O,
    input  wire T,
    inout  wire IO
);
    assign IO = T ? 1'bz : I;
    assign O  = IO;
endmodule

module BUFGMUX #(
    parameter CLK_SEL_TYPE = "SYNC"
) (
    input  wire I0,
    input  wire I1,
    input  wire S,
    output wire O
);
    assign O = S ? I1 : I0;
endmodule
/* verilator lint_on UNUSEDPARAM */
/* verilator lint_on DECLFILENAME */
