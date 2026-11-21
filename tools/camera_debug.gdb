# Source from ARM GDB after opening the ELF matching the running firmware.
# No Python support needed. This file never connects, resets, or flashes a board.
define ve-save
  if $argc != 2
    echo Usage: ve-save RAW_PATH METADATA_JSON_PATH (paths without spaces)\n
  else
    if g_camera_debug.state != 3 || g_camera_debug.result != 0
      echo Refused: no completed frame (state must be 3, result 0).\n
    else
      set $ve_w = g_camera_debug.width
      set $ve_h = g_camera_debug.height
      set $ve_mode = ($ve_w == 160 && $ve_h == 120) || ($ve_w == 320 && $ve_h == 240)
      set $ve_bytes = $ve_w * $ve_h * 2
      set $ve_addr = g_camera_debug.buffer_address
      set $ve_layout = $ve_mode && g_camera_debug.pixel_format == 0 && g_camera_debug.byte_order == 0 && g_camera_debug.stride_bytes == $ve_w * 2 && g_camera_debug.payload_bytes == $ve_bytes && g_camera_debug.dma_words == $ve_bytes / 4
      set $ve_range = ($ve_addr % 32 == 0) && $ve_addr >= 0x20000020 && $ve_addr <= 0x20080000 - 32 - $ve_bytes
      if !$ve_layout || !$ve_range || g_camera_debug.schema_version != 1 || g_camera_debug.sequence == 0 || g_camera_debug.remaining_words != 0 || g_camera_debug.events != 3 || g_camera_debug.guard_before_ok != 1 || g_camera_debug.guard_after_ok != 1 || g_camera_debug.dcmi_error != 0 || g_camera_debug.dma_error != 0
        echo Refused: invalid payload length, events, errors, or buffer guards.\n
      else
        set $ve_begin = (unsigned char *)g_camera_debug.buffer_address
        dump binary memory $arg0 $ve_begin ($ve_begin + g_camera_debug.payload_bytes)
        set logging file $arg1
        set logging overwrite on
        set logging redirect on
        set logging enabled on
        printf "{\n"
        printf "  \"schema_version\": %u,\n", g_camera_debug.schema_version
        printf "  \"state\": %u,\n", g_camera_debug.state
        printf "  \"result\": %u,\n", g_camera_debug.result
        printf "  \"sequence\": %u,\n", g_camera_debug.sequence
        printf "  \"buffer_address\": %u,\n", g_camera_debug.buffer_address
        printf "  \"payload_bytes\": %u,\n", g_camera_debug.payload_bytes
        printf "  \"width\": %u,\n", g_camera_debug.width
        printf "  \"height\": %u,\n", g_camera_debug.height
        printf "  \"stride_bytes\": %u,\n", g_camera_debug.stride_bytes
        printf "  \"pixel_format\": %u,\n", g_camera_debug.pixel_format
        printf "  \"byte_order\": %u,\n", g_camera_debug.byte_order
        printf "  \"color_bars\": %u,\n", g_camera_debug.color_bars
        printf "  \"dma_words\": %u,\n", g_camera_debug.dma_words
        printf "  \"remaining_words\": %u,\n", g_camera_debug.remaining_words
        printf "  \"events\": %u,\n", g_camera_debug.events
        printf "  \"dcmi_error\": %u,\n", g_camera_debug.dcmi_error
        printf "  \"dma_error\": %u,\n", g_camera_debug.dma_error
        printf "  \"guard_before_ok\": %u,\n", g_camera_debug.guard_before_ok
        printf "  \"guard_after_ok\": %u,\n", g_camera_debug.guard_after_ok
        printf "  \"dcache_enabled\": %u,\n", g_camera_debug.dcache_enabled
        printf "  \"sensor_error\": %u,\n", g_camera_debug.sensor_error
        printf "  \"failed_register\": %u,\n", g_camera_debug.failed_register
        printf "  \"expected_register_value\": %u,\n", g_camera_debug.expected_register_value
        printf "  \"observed_register_value\": %u,\n", g_camera_debug.observed_register_value
        printf "  \"timestamp_resolution_us\": %u,\n", g_camera_debug.timestamp_resolution_us
        printf "  \"capture_elapsed_us\": %u,\n", g_camera_debug.capture_elapsed_us
        printf "  \"started_at_us\": %llu,\n", g_camera_debug.started_at_us
        printf "  \"captured_at_us\": %llu,\n", g_camera_debug.captured_at_us
        printf "  \"processed_at_us\": %llu\n", g_camera_debug.processed_at_us
        printf "}\n"
        set logging enabled off
        set logging redirect off
        echo Saved completed RGB565 payload and metadata. Frame remains held.\n
      end
    end
  end
end
document ve-save
Save a held completed frame: ve-save RAW_PATH JSON_PATH
Use paths without spaces. Connect/halt only after the foreground CAMERA DONE
state=3 result=0 report. This command does not release or restart capture.
end
