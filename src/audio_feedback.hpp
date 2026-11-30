#pragma once
#include <string>

namespace replay {
// Plays an embedded 16-bit PCM WAV notification sound asynchronously with software gain amplification (25..200%).
void play_save_sound(const std::string& preset, int volume_percent);
void play_screenshot_sound(int volume_percent);
}
