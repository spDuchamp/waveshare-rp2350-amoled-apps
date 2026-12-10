// ES8311 codec: built-in microphone in, speaker out. 16-bit mono at 24 kHz.
//
// Audio is moved by DMA into a small ring and converted to/from a 1.4 s mono
// buffer by a 10 ms timer interrupt, so slow TF card writes or reads in the
// main loop do not cause gaps.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#define AUDIO_RATE 24000

bool audio_init(void);          // false if the codec does not answer
void audio_set_volume(int pct); // speaker volume 0..100

// Recording
void audio_rec_start(void);
int  audio_rec_read(int16_t *dst, int max);  // samples taken from the buffer
int  audio_rec_peak(void);                   // 0..32767 since last call
uint32_t audio_rec_overruns(void);           // samples lost because the buffer was full

// Playback
void audio_play_start(void);
int  audio_play_space(void);                 // samples that can be written now
int  audio_play_write(const int16_t *src, int n);
int  audio_play_queued(void);                // samples still waiting to be played
// Queues a sine tone (0 Hz = silence) after what is already queued.
// Returns false if there was not enough room for all of it.
bool audio_play_tone(int freq_hz, int ms, int amplitude);
void audio_stop(void);                       // stops recording or playback
