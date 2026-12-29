// SPDX-License-Identifier: MIT
// Pano5250 — Clean-room USB host bridge MMIO wrapper (ULPI / ISP1760 abstraction)
//
// Register map:
//   +0x00 CTRL     [0]=host_en, [1]=phy_rst
//   +0x04 STATUS   [0]=tx_ready, [1]=rx_avail, [2]=irq_in
//   +0x08 TX_DATA  [7:0] Write pushes byte to host TX FIFO
//   +0x0C RX_DATA  [7:0] Read pops byte from host RX FIFO

module pano5250_usb_bridge (
    input  wire        clk,
    input  wire        rst,

    input  wire        sel,
    input  wire [3:0]  addr,
    input  wire        we,
    input  wire [31:0] wdata,
    output reg  [31:0] rdata,

    // External PHY / host controller sideband
    output reg         usb_host_en,
    output reg         usb_phy_rst,
    input  wire        usb_irq_i,
    output reg  [7:0]  usb_tx_byte,
    output reg         usb_tx_valid,
    input  wire [7:0]  usb_rx_byte,
    input  wire        usb_rx_valid
);

    reg [7:0] rx_latch;
    reg       rx_avail;

    wire _unused_ok = |addr[1:0] | |wdata[31:8];

    always @(posedge clk) begin
        if (rst) begin
            usb_host_en  <= 1'b0;
            usb_phy_rst  <= 1'b1;
            usb_tx_byte  <= 8'd0;
            usb_tx_valid <= 1'b0;
            rx_latch     <= 8'd0;
            rx_avail     <= 1'b0;
        end else begin
            usb_tx_valid <= 1'b0;

            if (usb_rx_valid && !rx_avail) begin
                rx_latch <= usb_rx_byte;
                rx_avail <= 1'b1;
            end

            if (sel && we) begin
                case (addr[3:2])
                    2'd0: begin
                        usb_host_en <= wdata[0];
                        usb_phy_rst <= wdata[1];
                    end
                    2'd2: begin
                        usb_tx_byte  <= wdata[7:0];
                        usb_tx_valid <= 1'b1;
                    end
                    default: ;
                endcase
            end else if (sel && !we && (addr[3:2] == 2'd3)) begin
                rx_avail <= 1'b0;
            end
        end
    end

    always @(*) begin
        case (addr[3:2])
            2'd0:    rdata = {30'd0, usb_phy_rst, usb_host_en};
            2'd1:    rdata = {29'd0, usb_irq_i, rx_avail, 1'b1};
            2'd3:    rdata = {24'd0, rx_latch};
            default: rdata = 32'd0;
        endcase
    end

endmodule
