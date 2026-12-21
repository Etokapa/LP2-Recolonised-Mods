#pragma once
#include <mmsystem.h>
#include <filesystem>
#include <fstream>
#include "music_data.h"

namespace lpbmusic {
// The worker owns all device calls. After Load, beat data stays immutable; render threads
// only read atomically published position/clock flags and the immutable beat map.
class Player {
    PCM pcm;
    BeatMap map;
    HWAVEOUT device = nullptr;
    WAVEHDR buffer = {};
    bool loaded = false, paused = true;
    volatile LONG clockActive = 0;
    alignas(8) volatile LONGLONG positionUs = 0;
public:
    bool Load(const wchar_t* dir) {
        const std::filesystem::path root(dir);
        std::ifstream beatfile(root / "beats.txt");
        if (!beatfile || !map.Read(beatfile)) return false;
        std::ifstream wavefile(root / "track.wav", std::ios::binary);
        if (!wavefile || !pcm.Read(wavefile) || std::fabs(map.duration - double(pcm.Frames()) / pcm.rate) > .05) return false;
        loaded = true; return true;
    }
    bool HasTrack() const { return loaded; }
    double BPM() const { return map.bpm; }
    bool Toggle() {
        if (!loaded) return false;
        if (!device) {
            WAVEFORMATEX format = {};
            format.wFormatTag = WAVE_FORMAT_PCM; format.nChannels = pcm.channels;
            format.nSamplesPerSec = pcm.rate; format.wBitsPerSample = 16;
            format.nBlockAlign = pcm.channels * 2; format.nAvgBytesPerSec = pcm.rate * format.nBlockAlign;
            if (waveOutOpen(&device, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) { device = nullptr; return false; }
            buffer.lpData = reinterpret_cast<LPSTR>(pcm.samples.data());
            buffer.dwBufferLength = static_cast<DWORD>(pcm.samples.size());
            buffer.dwFlags = WHDR_BEGINLOOP | WHDR_ENDLOOP; buffer.dwLoops = 0xffffffff;
            if (waveOutPrepareHeader(device,&buffer,sizeof(buffer)) != MMSYSERR_NOERROR) {
                waveOutClose(device);device=nullptr;return false;
            }
            if (waveOutWrite(device,&buffer,sizeof(buffer)) != MMSYSERR_NOERROR) {
                waveOutUnprepareHeader(device,&buffer,sizeof(buffer));waveOutClose(device);device=nullptr;return false;
            }
            paused = false; InterlockedExchange(&clockActive,1); return true;
        }
        const MMRESULT result = paused ? waveOutRestart(device) : waveOutPause(device);
        if (result != MMSYSERR_NOERROR) return false;
        paused = !paused; return true;
    }
    bool Paused() const { return paused; }
    bool Restart() {
        if (!device) return true;
        if (waveOutReset(device) != MMSYSERR_NOERROR) return false;
        buffer.dwFlags = WHDR_PREPARED | WHDR_BEGINLOOP | WHDR_ENDLOOP;buffer.dwLoops = 0xffffffff;
        if (paused && waveOutPause(device) != MMSYSERR_NOERROR) return false;
        if (waveOutWrite(device,&buffer,sizeof(buffer)) != MMSYSERR_NOERROR) return false;
        InterlockedExchange64(&positionUs,0);return true;
    }
    void Tick() {
        if (!device) return;
        MMTIME time = {}; time.wType = TIME_SAMPLES;
        if (waveOutGetPosition(device,&time,sizeof(time)) != MMSYSERR_NOERROR) return;
        uint64_t frames = 0;
        if (time.wType == TIME_SAMPLES) frames = time.u.sample;
        else if (time.wType == TIME_BYTES) frames = time.u.cb / (pcm.channels * 2);
        else if (time.wType == TIME_MS) frames = uint64_t(time.u.ms) * pcm.rate / 1000;
        else return;
        frames %= pcm.Frames();
        InterlockedExchange64(&positionUs,static_cast<LONGLONG>(frames * 1000000 / pcm.rate));
    }
    bool Phase(double& phase) {
        if (!InterlockedCompareExchange(&clockActive,0,0)) return false;
        const double seconds = double(InterlockedCompareExchange64(&positionUs,0,0)) / 1000000;
        phase = map.Phase(seconds);return true;
    }
    bool BeatPosition(double& beats) {
        if (!InterlockedCompareExchange(&clockActive,0,0)) return false;
        const double seconds=double(InterlockedCompareExchange64(&positionUs,0,0))/1000000;
        beats=map.BeatPosition(seconds);return true;
    }
};
}
