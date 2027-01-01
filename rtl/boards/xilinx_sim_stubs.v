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

module DCM_SP #(
    parameter real    CLKDV_DIVIDE          = 2.0,
    parameter integer CLKFX_DIVIDE          = 1,
    parameter integer CLKFX_MULTIPLY        = 4,
    parameter         CLKIN_DIVIDE_BY_2     = "FALSE",
    parameter real    CLKIN_PERIOD          = 10.0,
    parameter         CLKOUT_PHASE_SHIFT    = "NONE",
    parameter         CLK_FEEDBACK          = "1X",
    parameter         DESKEW_ADJUST         = "SYSTEM_SYNCHRONOUS",
    parameter         DFS_FREQUENCY_MODE    = "LOW",
    parameter         DLL_FREQUENCY_MODE    = "LOW",
    parameter         DUTY_CYCLE_CORRECTION = "TRUE",
    parameter         FACTORY_JF            = 16'hC080,
    parameter integer PHASE_SHIFT           = 0,
    parameter         STARTUP_WAIT          = "FALSE"
) (
    input  wire       CLKIN,
    input  wire       CLKFB,
    input  wire       RST,
    input  wire       DSSEN,
    input  wire       PSINCDEC,
    input  wire       PSEN,
    input  wire       PSCLK,
    output wire       CLK0,
    output wire       CLK90,
    output wire       CLK180,
    output wire       CLK270,
    output wire       CLK2X,
    output wire       CLK2X180,
    output wire       CLKDV,
    output wire       CLKFX,
    output wire       CLKFX180,
    output wire       LOCKED,
    output wire       PSDONE,
    output wire [7:0] STATUS
);
    wire _unused = CLKFB | RST | DSSEN | PSINCDEC | PSEN | PSCLK;
    assign CLK0     = CLKIN;
    assign CLK90    = 1'b0;
    assign CLK180   = ~CLKIN;
    assign CLK270   = 1'b0;
    assign CLK2X    = CLKIN;
    assign CLK2X180 = ~CLKIN;
    assign CLKDV    = CLKIN;
    assign CLKFX    = CLKIN;
    assign CLKFX180 = ~CLKIN;
    assign LOCKED   = 1'b1;
    assign PSDONE   = 1'b0;
    assign STATUS   = 8'd0;
endmodule

module FDCE #(
    parameter INIT = 1'b0
) (
    input  wire C,
    input  wire CE,
    input  wire CLR,
    input  wire D,
    output reg  Q
);
    initial Q = INIT;
    always @(posedge C or posedge CLR) begin
        if (CLR)     Q <= 1'b0;
        else if (CE) Q <= D;
    end
endmodule

module FDPE #(
    parameter INIT = 1'b1
) (
    input  wire C,
    input  wire CE,
    input  wire PRE,
    input  wire D,
    output reg  Q
);
    initial Q = INIT;
    always @(posedge C or posedge PRE) begin
        if (PRE)     Q <= 1'b1;
        else if (CE) Q <= D;
    end
endmodule

module FDRE #(
    parameter INIT = 1'b0
) (
    input  wire C,
    input  wire CE,
    input  wire R,
    input  wire D,
    output reg  Q
);
    initial Q = INIT;
    always @(posedge C) begin
        if (R)       Q <= 1'b0;
        else if (CE) Q <= D;
    end
endmodule

module FDSE #(
    parameter INIT = 1'b1
) (
    input  wire C,
    input  wire CE,
    input  wire S,
    input  wire D,
    output reg  Q
);
    initial Q = INIT;
    always @(posedge C) begin
        if (S)       Q <= 1'b1;
        else if (CE) Q <= D;
    end
endmodule

module FDRE_1 #(
    parameter INIT = 1'b0
) (
    input  wire C,
    input  wire CE,
    input  wire R,
    input  wire D,
    output reg  Q
);
    initial Q = INIT;
    always @(negedge C) begin
        if (R)       Q <= 1'b0;
        else if (CE) Q <= D;
    end
endmodule

module FDSE_1 #(
    parameter INIT = 1'b1
) (
    input  wire C,
    input  wire CE,
    input  wire S,
    input  wire D,
    output reg  Q
);
    initial Q = INIT;
    always @(negedge C) begin
        if (S)       Q <= 1'b1;
        else if (CE) Q <= D;
    end
endmodule
/* verilator lint_on UNUSEDPARAM */
/* verilator lint_on DECLFILENAME */
