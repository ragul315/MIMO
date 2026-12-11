#pragma once
// I2S audio: INMP441 microphone (RX) and MAX98357A speaker amplifier (TX).
// Uses the ESP-IDF 5 standard I2S driver (the ESP32 Arduino core 3.x and 4.x).
// Compile-checked in Docker. NOT TESTED ON HARDWARE YET.

#include <driver/i2s_std.h>
#include "config.h"
#include "logic.h"

static i2s_chan_handle_t micRx = nullptr;
static i2s_chan_handle_t spkTx = nullptr;

void micBegin() {
  i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  i2s_new_channel(&chan, nullptr, &micRx);

  i2s_std_config_t std = {};
  std.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(MIC_RATE);
  std.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO);
  std.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;  // INMP441 L/R pin tied to GND = left slot
  std.gpio_cfg.mclk = I2S_GPIO_UNUSED;
  std.gpio_cfg.bclk = (gpio_num_t)PIN_MIC_SCK;
  std.gpio_cfg.ws = (gpio_num_t)PIN_MIC_WS;
  std.gpio_cfg.dout = I2S_GPIO_UNUSED;
  std.gpio_cfg.din = (gpio_num_t)PIN_MIC_SD;

  i2s_channel_init_std_mode(micRx, &std);
  i2s_channel_enable(micRx);
}

void speakerBegin() {
  i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
  i2s_new_channel(&chan, &spkTx, nullptr);

  i2s_std_config_t std = {};
  std.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(TTS_RATE);
  std.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_MONO);
  std.gpio_cfg.mclk = I2S_GPIO_UNUSED;
  std.gpio_cfg.bclk = (gpio_num_t)PIN_SPK_BCLK;
  std.gpio_cfg.ws = (gpio_num_t)PIN_SPK_LRC;
  std.gpio_cfg.dout = (gpio_num_t)PIN_SPK_DIN;
  std.gpio_cfg.din = I2S_GPIO_UNUSED;

  i2s_channel_init_std_mode(spkTx, &std);
  i2s_channel_enable(spkTx);
}

// Records 16-bit mono samples into `out` while `keepGoing()` is true.
// Returns the number of samples written (capped at maxSamples).
template <typename KeepGoing>
size_t micRecord(int16_t* out, size_t maxSamples, KeepGoing keepGoing) {
  int32_t raw[256];
  size_t total = 0;
  while (keepGoing() && total < maxSamples) {
    size_t bytesRead = 0;
    if (i2s_channel_read(micRx, raw, sizeof(raw), &bytesRead, portMAX_DELAY) != ESP_OK) break;
    size_t n = bytesRead / sizeof(int32_t);
    for (size_t i = 0; i < n && total < maxSamples; i++) {
      out[total++] = micSampleTo16(raw[i]);
    }
  }
  return total;
}

// Plays 16-bit mono PCM at TTS_RATE, scaled by volume (0..VOLUME_MAX).
void speakerPlay(const int16_t* pcm, size_t samples, int volume) {
  const float gain = volumeGain(volume);
  static int16_t chunk[512];
  for (size_t i = 0; i < samples; i += 512) {
    size_t n = min((size_t)512, samples - i);
    for (size_t j = 0; j < n; j++) chunk[j] = (int16_t)(pcm[i + j] * gain);
    size_t written = 0;
    i2s_channel_write(spkTx, chunk, n * sizeof(int16_t), &written, portMAX_DELAY);
  }
}
