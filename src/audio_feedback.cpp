#include "audio_feedback.hpp"
#include "platform.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <thread>
#include <vector>

namespace replay {
namespace {
struct PcmWave {
    WAVEFORMATEX format{};
    std::vector<int16_t> samples;
};

bool parse_wav_resource(int resource_id, PcmWave& out) {
    const HMODULE module = GetModuleHandleW(nullptr);
    const HRSRC res = FindResourceW(module, MAKEINTRESOURCEW(resource_id), L"WAVE");
    if (!res) return false;
    const HGLOBAL loaded = LoadResource(module, res);
    if (!loaded) return false;
    const auto* data = static_cast<const uint8_t*>(LockResource(loaded));
    const DWORD size = SizeofResource(module, res);
    if (!data || size < 12) return false;
    if (std::memcmp(data, "RIFF", 4) != 0 || std::memcmp(data + 8, "WAVE", 4) != 0) return false;

    bool have_fmt = false, have_data = false;
    size_t offset = 12;
    while (offset + 8 <= size) {
        char id[4];
        std::memcpy(id, data + offset, 4);
        uint32_t chunk_size = 0;
        std::memcpy(&chunk_size, data + offset + 4, 4);
        offset += 8;
        if (offset + chunk_size > size) break;

        if (std::memcmp(id, "fmt ", 4) == 0 && chunk_size >= 16) {
            std::memcpy(&out.format, data + offset, std::min<size_t>(chunk_size, sizeof(WAVEFORMATEX)));
            out.format.cbSize = 0;
            have_fmt = out.format.wFormatTag == WAVE_FORMAT_PCM && out.format.wBitsPerSample == 16 &&
                       out.format.nChannels >= 1 && out.format.nChannels <= 2 && out.format.nSamplesPerSec > 0;
        } else if (std::memcmp(id, "data", 4) == 0 && chunk_size >= 2) {
            const size_t count = chunk_size / sizeof(int16_t);
            out.samples.resize(count);
            std::memcpy(out.samples.data(), data + offset, count * sizeof(int16_t));
            have_data = !out.samples.empty();
        }
        offset += chunk_size + (chunk_size & 1u);
    }
    return have_fmt && have_data;
}

int16_t amplify_sample(int16_t sample, double gain) {
    const double scaled = (static_cast<double>(sample) / 32768.0) * gain;
    // Soft-knee saturation above 0.85 prevents harsh digital clipping when amplifying >100%.
    double limited = scaled;
    const double mag = std::abs(scaled);
    if (mag > 0.85) {
        limited = (scaled >= 0.0 ? 1.0 : -1.0) * (0.85 + 0.15 * std::tanh((mag - 0.85) / 0.15));
    }
    return static_cast<int16_t>(std::clamp(std::lround(limited * 32767.0), -32768L, 32767L));
}

void play_resource(int resource_id, int volume_percent) {
    if (headless_mode()) return;
    const int clamped = std::clamp(volume_percent, 0, 200);
    if (clamped == 0) return;
    PcmWave wave;
    if (!parse_wav_resource(resource_id, wave)) {
        // Fallback to PlaySoundW if the resource format is unexpected.
        PlaySoundW(MAKEINTRESOURCEW(resource_id), GetModuleHandleW(nullptr), SND_RESOURCE | SND_ASYNC | SND_NODEFAULT);
        return;
    }
    const double gain = static_cast<double>(clamped) / 100.0;
    if (clamped != 100) {
        for (auto& sample : wave.samples) sample = amplify_sample(sample, gain);
    }
    std::thread([wave = std::move(wave)]() mutable {
        HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!done) return;
        HWAVEOUT handle = nullptr;
        if (waveOutOpen(&handle, WAVE_MAPPER, &wave.format, reinterpret_cast<DWORD_PTR>(done), 0, CALLBACK_EVENT) != MMSYSERR_NOERROR) {
            CloseHandle(done);
            return;
        }
        WAVEHDR header{};
        header.lpData = reinterpret_cast<LPSTR>(wave.samples.data());
        header.dwBufferLength = static_cast<DWORD>(wave.samples.size() * sizeof(int16_t));
        if (waveOutPrepareHeader(handle, &header, sizeof(header)) == MMSYSERR_NOERROR) {
            ResetEvent(done);
            if (waveOutWrite(handle, &header, sizeof(header)) == MMSYSERR_NOERROR) {
                WaitForSingleObject(done, 5000);
            }
            waveOutUnprepareHeader(handle, &header, sizeof(header));
        }
        waveOutClose(handle);
        CloseHandle(done);
    }).detach();
}
}

void play_save_sound(const std::string& preset, int volume_percent) {
    const int id = preset == "ping" ? 106 : preset == "swoosh" ? 107 : preset == "pop" ? 108 : preset == "ding" ? 109 : 105;
    play_resource(id, volume_percent);
}

void play_screenshot_sound(int volume_percent) {
    play_resource(104, volume_percent);
}
}
