/*
This file is part of Espruino, a JavaScript interpreter for Microcontrollers
 * adapted from source written by Chris Osborn <fozztexx@fozztexx.com>
 * http://insentricity.com
 * and https://github.com/cashoefman/ESP32-C3-Rainbow-LED-Strip/blob/master/components/led_strip for C3 port
 *
 * Copyright (C) 2013 Gordon Williams <gw@pur3.co.uk>
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 *
 * ----------------------------------------------------------------------------
 * ESP32 specific exposed components for neopixel.
 * ----------------------------------------------------------------------------
 */

#include <stdio.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <driver/gpio.h>

// IDF version-specific includes
  #include "driver/rmt_tx.h"
  #include "driver/rmt_encoder.h"
  #include "hal/rmt_types.h"
  #include "esp_intr_alloc.h"
  static rmt_channel_handle_t neopixel_tx_chan = NULL;
  static rmt_encoder_handle_t neopixel_encoder = NULL;
  static gpio_num_t neopixel_gpio_num = GPIO_NUM_NC;

#include "esp32_neopixel.h"
#include "jshardware.h"  // For jshGetPinFromVar

// Common constants
#define RMTCHANNEL  0
#define MAX_PULSES  64
#define BUFFERS         8
#define DIVIDER    4 /* Above 4, timings start to deviate*/
#define DURATION  12.5 /* minimum time of a single RMT duration */

#define WS2812_T0H_NS (350)
#define WS2812_T0L_NS (900)
#define WS2812_T1H_NS (900)
#define WS2812_T1L_NS (350)
#define WS2812_RESET_US (280)

#define PULSE_T0H  (  WS2812_T0H_NS / (DURATION * DIVIDER))
#define PULSE_T1H  (  WS2812_T1H_NS / (DURATION * DIVIDER))
#define PULSE_T0L  (  WS2812_T0L_NS / (DURATION * DIVIDER))
#define PULSE_T1L  (  WS2812_T1L_NS / (DURATION * DIVIDER))
#define PULSE_TRS  (50000 / (DURATION * DIVIDER))

// Legacy data (IDF < 5 only)

int neopixelConfiguredGPIO = -1;


extern void esp_rom_gpio_connect_out_signal(uint32_t gpio_num, uint32_t signal_idx, bool out_inv, bool oen_inv);

// RMT symbols for a 0 bit, a 1 bit and the reset (set in neopixel_rmt_init_v5)
static rmt_symbol_word_t neopixel_bit0, neopixel_bit1, neopixel_reset;

// Simple encoder callback: encodes the bytes on the fly into RMT memory (no buffer for the whole strip).
// Each pixel is sent as rgbData[1], rgbData[0], rgbData[2] (same order as before), MSB first, then one reset symbol.
static size_t RMT_ENCODER_FUNC_ATTR neopixel_encode(const void *data, size_t data_size, size_t symbols_written,
                                                    size_t symbols_free, rmt_symbol_word_t *symbols, bool *done, void *arg) {
  const uint8_t *rgb = (const uint8_t *)data;
  size_t bits = data_size * 8, n = 0, s = symbols_written;
  while (n < symbols_free && s < bits) {
    size_t i = s >> 3, c = i % 3;
    uint8_t v = rgb[i - c + (c == 0 ? 1 : (c == 1 ? 0 : 2))];
    symbols[n++] = (v & (0x80 >> (s & 7))) ? neopixel_bit1 : neopixel_bit0;
    s++;
  }
  if (s == bits && n < symbols_free) {
    symbols[n++] = neopixel_reset;
    *done = true;
  }
  return n;
}

static esp_err_t neopixel_rmt_init_v5(gpio_num_t gpio_num) {
  if (neopixelConfiguredGPIO == (int)gpio_num) {
    if (neopixel_tx_chan != NULL && neopixel_gpio_num == gpio_num) {
      return ESP_OK;
    }
  }
  
  if (neopixel_tx_chan != NULL) {
    rmt_disable(neopixel_tx_chan);
    rmt_del_channel(neopixel_tx_chan);
    if (neopixel_encoder) {
      rmt_del_encoder(neopixel_encoder);
    }
    if (neopixel_gpio_num != GPIO_NUM_NC) {
      esp_rom_gpio_connect_out_signal((uint32_t)neopixel_gpio_num, 256, false, false);
    }
    neopixel_tx_chan = NULL;
    neopixel_encoder = NULL;
    neopixel_gpio_num = GPIO_NUM_NC;
  }

  // Create TX channel (10MHz resolution)
  rmt_tx_channel_config_t tx_config = {
    .gpio_num = gpio_num,
    .clk_src = RMT_CLK_SRC_DEFAULT,
    .resolution_hz = 10000000,  // 10MHz = 100ns/tick
    .mem_block_symbols = 64,
    .trans_queue_depth = 4,
    .flags = {
      .invert_out = false,
      .with_dma = false,
    },
  };
  ESP_ERROR_CHECK(rmt_new_tx_channel(&tx_config, &neopixel_tx_chan));
  ESP_ERROR_CHECK(rmt_enable(neopixel_tx_chan));

  // Timings @ 10MHz (100ns/tick, rounded): T0H 4, T0L 9, T1H 9, T1L 4, reset 2800
  neopixel_bit0 = (rmt_symbol_word_t){ .duration0 = (WS2812_T0H_NS + 50) / 100, .level0 = 1, .duration1 = (WS2812_T0L_NS + 50) / 100, .level1 = 0 };
  neopixel_bit1 = (rmt_symbol_word_t){ .duration0 = (WS2812_T1H_NS + 50) / 100, .level0 = 1, .duration1 = (WS2812_T1L_NS + 50) / 100, .level1 = 0 };
  neopixel_reset = (rmt_symbol_word_t){ .duration0 = WS2812_RESET_US * 10, .level0 = 0, .duration1 = 0, .level1 = 0 };
  rmt_simple_encoder_config_t enc_config = { .callback = neopixel_encode };
  ESP_ERROR_CHECK(rmt_new_simple_encoder(&enc_config, &neopixel_encoder));
  
  neopixel_gpio_num = gpio_num;
  neopixelConfiguredGPIO = (int)gpio_num;
  rmt_tx_wait_all_done(neopixel_tx_chan, pdMS_TO_TICKS(100));
  return ESP_OK;
}

static bool neopixel_write_v5(gpio_num_t gpio_num, unsigned char *rgbData, size_t rgbSize) {
  if (neopixel_rmt_init_v5(gpio_num) != ESP_OK) {
    return false;
  }
  
  // Transmit - the encoder reads rgbData while sending, so wait until the transfer is done
  rmt_transmit_config_t tx_config = {.loop_count = 0};
  esp_err_t ret = rmt_transmit(neopixel_tx_chan, neopixel_encoder, rgbData, rgbSize, &tx_config);
  if (ret == ESP_OK) ret = rmt_tx_wait_all_done(neopixel_tx_chan, -1);
  
  if (ret != ESP_OK) return false;
  return true;
}



void neopixel_init(int gpioNum) {
  neopixel_gpio_num = (gpio_num_t)gpioNum;
}

void esp32_neopixelPinStateChanged(Pin pin) {
  if ((int)pin == neopixelConfiguredGPIO) neopixelConfiguredGPIO = -1;
}

bool esp32_neopixelWrite(Pin pin, unsigned char *rgbData, size_t rgbSize) {
  if (!jshIsPinValid(pin)) {
    return false;
  }

  gpio_num_t gpio_num = (gpio_num_t)pin;
  
  return neopixel_write_v5(gpio_num, rgbData, rgbSize);
}
