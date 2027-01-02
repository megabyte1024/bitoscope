# SPDX-License-Identifier: MIT

add_library(bitoscope_decoders_lowlevel STATIC
    can_frame.cpp
    cjtag_commands.cpp
    cjtag_link.cpp
    espi_commands.cpp
    espi_declaration.cpp
    espi_link.cpp
    espi_output.cpp
    espi_packets.cpp
    espi_registers.cpp
    espi_transaction.cpp
    espi_wires.cpp
    dali_commands.cpp
    dali_frames.cpp
    dali_line.cpp
    flexray_frame.cpp
    flexray_header.cpp
    flexray_line.cpp
    frame_search.cpp
    i3c_bus.cpp
    i3c_commands.cpp
    i3c_declaration.cpp
    i3c_lines.cpp
    i3c_operations.cpp
    i3c_segments.cpp
    infrared_frames.cpp
    infrared_timing.cpp
    itm_packets.cpp
    jtag_shifts.cpp
    jtag_tap.cpp
    lowlevel_decoders.cpp
    lpc_bus.cpp
    lpc_declaration.cpp
    manchester_line.cpp
    mipi_lines.cpp
    mipi_sequence.cpp
    native_can.cpp
    native_cjtag.cpp
    native_dali.cpp
    native_espi.cpp
    native_flexray.cpp
    native_i2c.cpp
    native_i2s.cpp
    native_i3c.cpp
    native_infrared.cpp
    native_jtag.cpp
    native_lpc.cpp
    native_manchester.cpp
    native_mdio.cpp
    native_onewire.cpp
    native_parallel.cpp
    native_ps2.cpp
    native_psi5.cpp
    native_rffe.cpp
    native_sd_bus.cpp
    native_sent.cpp
    native_spi.cpp
    native_spmi.cpp
    native_swd.cpp
    native_swim.cpp
    native_swo.cpp
    native_tpiu.cpp
    native_uart.cpp
    native_usb.cpp
    onewire_bus.cpp
    psi5_frame.cpp
    psi5_line.cpp
    rffe_bus.cpp
    rffe_declaration.cpp
    rffe_registers.cpp
    sd_bus_data.cpp
    sd_bus_declaration.cpp
    sd_bus_tokens.cpp
    sent_line.cpp
    sent_pulse.cpp
    sent_search.cpp
    sent_serial.cpp
    source_watch.cpp
    spmi_arbitration.cpp
    spmi_bus.cpp
    spmi_declaration.cpp
    swd_ports.cpp
    swd_search.cpp
    swim_frames.cpp
    swim_line.cpp
    swo_line.cpp
    swo_manchester.cpp
    swo_rate.cpp
    swo_stream.cpp
    swo_uart.cpp
    tpiu_frame.cpp
    tpiu_stream.cpp
    trace_frames.cpp
    trace_output.cpp
    usb_bus.cpp
    usb_declaration.cpp
    usb_lines.cpp
    usb_packet.cpp
    usb_request_text.cpp
    usb_requests.cpp
    usb_speed.cpp
    usb_transactions.cpp
)
target_include_directories(bitoscope_decoders_lowlevel PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(bitoscope_decoders_lowlevel
    PUBLIC bitoscope_decoder_c_sdk
    PRIVATE bitoscope_display_text
)
target_compile_features(bitoscope_decoders_lowlevel PUBLIC cxx_std_23)
bitoscope_enable_warnings(bitoscope_decoders_lowlevel)

add_executable(decoders_lowlevel main.cpp)
target_link_libraries(decoders_lowlevel PRIVATE bitoscope_decoders_lowlevel)
bitoscope_decoder_plugin_executable(decoders_lowlevel)
target_compile_features(decoders_lowlevel PRIVATE cxx_std_23)
bitoscope_enable_warnings(decoders_lowlevel)
