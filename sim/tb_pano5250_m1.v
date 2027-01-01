// SPDX-License-Identifier: MIT
// Pano5250 — Self-checking Icarus Verilog testbench for M1 RV32IM SoC

`timescale 1ns/1ps

module tb_pano5250_m1;

    reg clk = 1'b0;
    always #5 clk = ~clk;

    reg rst = 1'b1;

    wire        uart_txd;
    wire        spi_cs_n, spi_clk, spi_mosi;
    wire [31:0] gpio_out;
    wire [7:0]  d0_r, d0_g, d0_b, d1_r, d1_g, d1_b;
    wire        d0_hs, d0_vs, d0_de, d1_hs, d1_vs, d1_de;
    wire        cpu_halted;
    wire [31:0] cpu_pc;

    pano5250_soc #(
        .BOOT_HEX   ("build/fw_m1.hex"),
        .FONT_HEX   ("build/font_8x16.hex"),
        .SRAM_WORDS (4096),
        .SRAM_AW    (12),
        .NUM_HEADS  (1),
        .UART_DIV   (16'd4)
    ) dut (
        .clk        (clk),
        .pix_clk    (clk),
        .pix_clk_ready (1'b1),
        .rst        (rst),
        .uart_txd   (uart_txd),
        .uart_rxd   (1'b1),
        .spi_cs_n   (spi_cs_n),
        .spi_clk    (spi_clk),
        .spi_mosi   (spi_mosi),
        .spi_miso   (spi_mosi), // loopback
        .gpio_out     (gpio_out),
        .gpio_in      (32'h1234_5678),
        .audio_scl_i  (1'b1),
        .audio_sda_i  (1'b1),
        .usb_irq_i       (1'b0),
        .usb_rx_byte     (8'd0),
        .usb_rx_valid    (1'b0),
        .ulpi_clk        (1'b0),
        .ulpi_pll_locked (1'b0),
        .ulpi_dir        (1'b0),
        .ulpi_nxt        (1'b0),
        .ulpi_data_i     (8'd0),
        .usb_dcm_locked  (1'b0),
        .usb_d_i         (16'd0),
        .uhub_hs_ind     (1'b0),
        .uhub_scl_i      (1'b1),
        .uhub_sda_i      (1'b1),
        .eth_tx_clk   (1'b0),
        .eth_rx_clk   (1'b0),
        .eth_rx_dv    (1'b0),
        .eth_rxd      (8'd0),
        .eth_mdio_i   (1'b1),
        .lpddr_init_done (1'b0),
        .lpddr_rdata     (32'd0),
        .lpddr_rvalid    (1'b0),
        .lpddr_ready     (1'b0),
        .d0_r       (d0_r),
        .d0_g       (d0_g),
        .d0_b       (d0_b),
        .d0_hsync   (d0_hs),
        .d0_vsync   (d0_vs),
        .d0_de      (d0_de),
        .d0_video_mode (),
        .d1_r       (d1_r),
        .d1_g       (d1_g),
        .d1_b       (d1_b),
        .d1_hsync   (d1_hs),
        .d1_vsync   (d1_vs),
        .d1_de      (d1_de),
        .cpu_halted (cpu_halted),
        .cpu_pc     (cpu_pc)
    );

    // Simple UART receiver matching DIV = 4 cycles/bit
    reg [7:0] rx_buf [0:31];
    integer   rx_len = 0;

    initial begin : uart_mon
        integer b;
        reg [7:0] ch;
        forever begin
            @(negedge uart_txd);
            if (!rst) begin
                // Wait half bit + 1 bit to center of bit 0
                repeat (6) @(posedge clk);
                for (b = 0; b < 8; b = b + 1) begin
                    ch[b] = uart_txd;
                    repeat (4) @(posedge clk);
                end
                if (rx_len < 32) begin
                    rx_buf[rx_len] = ch;
                    rx_len = rx_len + 1;
                end
            end
        end
    end

    integer pass_cnt = 0;
    integer fail_cnt = 0;
    integer timeout = 0;
    integer k;
    reg [8*15-1:0] expected_msg;
    reg [8*15-1:0] got_msg;

    initial begin
        expected_msg = "PANO5250 M1 OK\n";
        repeat (10) @(posedge clk);
        rst = 1'b0;

        while (!cpu_halted && timeout < 50000) begin
            @(posedge clk);
            timeout = timeout + 1;
        end

        // Allow last UART byte stop bit to finish
        repeat (40) @(posedge clk);

        if (cpu_halted) pass_cnt = pass_cnt + 1;
        else begin
            $display("FAIL [CPU halted]: timeout at pc=0x%08h", cpu_pc);
            fail_cnt = fail_cnt + 1;
        end

        if (gpio_out === 32'h0000_0055) pass_cnt = pass_cnt + 1;
        else begin
            $display("FAIL [GPIO_OUT]: got 0x%08h, expected 0x00000055", gpio_out);
            fail_cnt = fail_cnt + 1;
        end

        got_msg = 0;
        for (k = 0; k < 15 && k < rx_len; k = k + 1) begin
            got_msg = (got_msg << 8) | rx_buf[k];
        end
        if (rx_len == 15 && got_msg == expected_msg) pass_cnt = pass_cnt + 1;
        else begin
            $display("FAIL [UART msg]: len=%0d got='%0s'", rx_len, got_msg);
            fail_cnt = fail_cnt + 1;
        end

        if (dut.u_disp0.cell_ram[0] === 16'h0041 && dut.u_disp0.cell_ram[1] === 16'h0242)
            pass_cnt = pass_cnt + 1;
        else begin
            $display("FAIL [Display Cell RAM]: [0]=0x%04h [1]=0x%04h",
                     dut.u_disp0.cell_ram[0], dut.u_disp0.cell_ram[1]);
            fail_cnt = fail_cnt + 1;
        end

        $display("=============================================");
        $display("Pano5250 M1 SoC Testbench: %0d PASS, %0d FAIL (cycles=%0d)",
                 pass_cnt, fail_cnt, timeout);
        $display("=============================================");
        if (fail_cnt != 0) $fatal(1, "M1 testbench failed");
        $finish;
    end

endmodule
