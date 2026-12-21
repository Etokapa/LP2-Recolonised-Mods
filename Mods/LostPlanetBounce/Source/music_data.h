#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <istream>
#include <vector>

namespace lpbmusic {
struct BeatMap {
    double bpm = 120, duration = 0;
    std::vector<double> beats;
    bool Read(std::istream& input) {
        std::string magic; size_t count = 0;
        if (!(input >> magic >> bpm >> duration >> count) || magic != "LPB_BEATS_1" ||
            !std::isfinite(bpm) || bpm < 30 || bpm > 300 || !std::isfinite(duration) ||
            duration < 2 || duration > 600 || count < 2 || count > 100000) return false;
        std::vector<double> parsed(count);
        double previous = -1;
        for (double& beat : parsed) {
            if (!(input >> beat) || !std::isfinite(beat) || beat < 0 || beat >= duration || beat <= previous) return false;
            previous = beat;
        }
        std::string extra; if (input >> extra) return false;
        beats.swap(parsed); return true;
    }
    double Phase(double seconds) const {
        if (beats.size() < 2) return seconds * bpm / 60;
        const auto right = std::upper_bound(beats.begin(), beats.end(), seconds);
        size_t a = right == beats.begin() ? 0 : size_t(right - beats.begin() - 1);
        if (a + 1 >= beats.size()) a = beats.size() - 2;
        return (seconds - beats[a]) / (beats[a + 1] - beats[a]);
    }
    double BeatPosition(double seconds) const {
        if (beats.size()<2) return seconds*bpm/60;
        const auto right=std::upper_bound(beats.begin(),beats.end(),seconds);
        size_t a=right==beats.begin()?0:size_t(right-beats.begin()-1);
        if(a+1>=beats.size())a=beats.size()-2;
        return double(a)+(seconds-beats[a])/(beats[a+1]-beats[a]);
    }
};
struct PCM {
    uint32_t rate = 0;
    uint16_t channels = 0;
    std::vector<uint8_t> samples;
    uint32_t Frames() const { return uint32_t(samples.size() / (channels * 2)); }
    static uint16_t U16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }
    static uint32_t U32(const uint8_t* p) { return uint32_t(p[0]) | uint32_t(p[1]) << 8 | uint32_t(p[2]) << 16 | uint32_t(p[3]) << 24; }
    bool Read(std::istream& stream) {
        stream.seekg(0, std::ios::end); const auto size = stream.tellg();
        if (size < 44 || size > 96 * 1024 * 1024) return false;
        stream.seekg(0); std::vector<uint8_t> file(static_cast<size_t>(size));
        if (!stream.read(reinterpret_cast<char*>(file.data()), size)) return false;
        if (std::memcmp(file.data(), "RIFF", 4) || std::memcmp(file.data()+8,"WAVE",4) || U32(file.data()+4) != file.size()-8) return false;
        bool format = false, data = false;
        for (size_t at = 12; at + 8 <= file.size();) {
            const uint32_t n = U32(file.data()+at+4); const size_t payload = at + 8;
            if (n > file.size() - payload) return false;
            const uint8_t* p = file.data() + payload;
            if (!std::memcmp(file.data()+at,"fmt ",4)) {
                if (format || n < 16 || U16(p) != 1 || U16(p+14) != 16) return false;
                channels = U16(p+2); rate = U32(p+4);
                if (channels != 2 || rate != 44100 || U16(p+12) != 4 || U32(p+8) != rate * 4) return false;
                format = true;
            } else if (!std::memcmp(file.data()+at,"data",4)) {
                if (data || !n || n % 4) return false;
                samples.assign(p,p+n); data = true;
            }
            at = payload + n + (n & 1);
        }
        return format && data && double(Frames()) / rate >= 2 && double(Frames()) / rate <= 600;
    }
};
}
