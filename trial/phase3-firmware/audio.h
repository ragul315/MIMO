#pragma once
// I2S audio: INMP441 microphone (RX) and MAX98357A amplifier (TX).
// Only short, time-limited calls here. The audio task (jobs.h) does the looping, so
// nothing in the main loop ever waits for sound to finish.
// Compile-checked in Docker. NOT TESTED ON HARDWARE YET.

#include <driver/i2s_std.h>
#include "config.h"
#include "logic.h"

static i2s_chan_handle_t micRx = nullptr;
static i2s_chan_handle_t spkTx = nullptr;

inline void micBegin() {
  i2s_chan_config_t chan = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  i2s_new_channel(&chan, nullptr, &micRx);

  i2s_std_config_t std = {};
  std.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(MIC_RATE);
  std.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_MONO);
  std.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;
  std.gpio_cfg.mclk = I2S_GPIO_UNUSED;
  std.gpio_cfg.bclk = (gpio_num_t)PIN_MIC_SCK;
  std.gpio_cfg.ws = (gpio_num_t)PIN_MIC_WS;
  std.gpio_cfg.dout = I2S_GPIO_UNUSED;
  std.gpio_cfg.din = (gpio_num_t)PIN_MIC_SD;

  i2s_channel_init_std_mode(micRx, &std);
  i2s_channel_enable(micRx);
}

inline void speakerBegin() {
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

// Reads up to maxSamples 16-bit mono samples, waiting at most timeoutMs. Returns the count.
inline size_t micReadChunk(int16_t* out, size_t maxSamples, uint32_t timeoutMs) {
  int32_t raw[256];
  size_t want = maxSamples < 256 ? maxSamples : 256;
  size_t bytesRead = 0;
  if (i2s_channel_read(micRx, raw, want * sizeof(int32_t), &bytesRead, timeoutMs) != ESP_OK) return 0;
  size_t n = bytesRead / sizeof(int32_t);
  for (size_t i = 0; i < n; i++) out[i] = micSampleTo16(raw[i]);
  return n;
}

// Writes samples at the given volume, waiting at most timeoutMs. Returns the count written.
inline size_t spkWriteChunk(const int16_t* pcm, size_t samples, float gain, uint32_t timeoutMs) {
  static int16_t chunk[256];
  size_t n = samples < 256 ? samples : 256;
  for (size_t i = 0; i < n; i++) chunk[i] = scaleSample(pcm[i], gain);
  size_t written = 0;
  if (i2s_channel_write(spkTx, chunk, n * sizeof(int16_t), &written, timeoutMs) != ESP_OK) return 0;
  return written / sizeof(int16_t);
}
