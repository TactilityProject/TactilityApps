/*
 * bleep_render - render a .bleep song to a mono 16-bit WAV on the host.
 *
 * This is a development tool for fast music iteration: it uses the same Bleep Synth/Sequencer as
 * the game, with the game's music gain by default, so a preview sounds like the device output.
 *
 * Build (from the repository root, with a C++17 compiler):
 *   g++ -std=c++17 -O2 -I Libraries/Bleep/Include \
 *       Apps/Hypersonic/tools/bleep_render.cpp \
 *       Libraries/Bleep/Source/Song.cpp \
 *       Libraries/Bleep/Source/Synth.cpp \
 *       Libraries/Bleep/Source/Sequencer.cpp \
 *       -o build/bleep_render
 *
 * Usage:
 *   bleep_render song.bleep out.wav [--loops N] [--bars A-B] [--stems] [--gain N]
 *
 *   --loops N   how many times to render the song loop (default 2)
 *   --bars A-B  1-based inclusive bar range to loop (default: the whole song)
 *   --stems     also write out-lead.wav, out-harmony.wav, out-bass.wav and out-drums.wav
 *   --gain N    integer gain applied to the mix (default 11, matching the game)
 */

#include <Bleep/Sequencer.h>
#include <Bleep/Song.h>
#include <Bleep/Synth.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace {

void writeLe16(std::ofstream& file, uint16_t value) {
    const char bytes[2] = {
        static_cast<char>(value & 0xFF),
        static_cast<char>((value >> 8) & 0xFF),
    };
    file.write(bytes, sizeof(bytes));
}

void writeLe32(std::ofstream& file, uint32_t value) {
    const char bytes[4] = {
        static_cast<char>(value & 0xFF),
        static_cast<char>((value >> 8) & 0xFF),
        static_cast<char>((value >> 16) & 0xFF),
        static_cast<char>((value >> 24) & 0xFF),
    };
    file.write(bytes, sizeof(bytes));
}

bool writeWav(const std::string& path, const std::vector<int16_t>& samples) {
    std::ofstream file(path, std::ios::binary);
    if (!file) {
        std::cerr << "bleep_render: cannot write " << path << "\n";
        return false;
    }

    const uint32_t dataSize = static_cast<uint32_t>(samples.size() * sizeof(int16_t));
    const uint32_t riffSize = 36 + dataSize;
    const uint16_t channels = 1;
    const uint32_t sampleRate = bleep::SAMPLE_RATE;
    const uint16_t bitsPerSample = 16;
    const uint16_t blockAlign = channels * bitsPerSample / 8;
    const uint32_t byteRate = sampleRate * blockAlign;

    file.write("RIFF", 4);
    writeLe32(file, riffSize);
    file.write("WAVE", 4);
    file.write("fmt ", 4);
    writeLe32(file, 16); // fmt chunk size
    writeLe16(file, 1); // PCM
    writeLe16(file, channels);
    writeLe32(file, sampleRate);
    writeLe32(file, byteRate);
    writeLe16(file, blockAlign);
    writeLe16(file, bitsPerSample);
    file.write("data", 4);
    writeLe32(file, dataSize);
    for (int16_t sample : samples) {
        writeLe16(file, static_cast<uint16_t>(sample));
    }
    return true;
}

std::string withoutWavExtension(const std::string& path) {
    const std::string suffix = ".wav";
    if (path.size() >= suffix.size() &&
        path.compare(path.size() - suffix.size(), suffix.size(), suffix) == 0) {
        return path.substr(0, path.size() - suffix.size());
    }
    return path;
}

bool render(
    const bleep::Song& song,
    const std::string& path,
    int firstBar,
    int lastBar,
    int loops,
    int gain,
    uint8_t muteMask
) {
    bleep::Synth synth;
    bleep::Sequencer sequencer;
    if (firstBar >= 0 && lastBar >= firstBar) {
        sequencer.setLoop(firstBar, lastBar);
    }
    sequencer.setMuted(muteMask);
    sequencer.start(synth, &song, firstBar >= 0 ? firstBar : 0);

    const int barCount = (lastBar >= firstBar)
        ? lastBar - firstBar + 1
        : static_cast<int>(song.bars.size());
    const int samplesPerLoop = barCount * bleep::ROWS_PER_BAR * song.rowLength();
    const int totalSamples = samplesPerLoop * loops;
    std::vector<int16_t> samples(static_cast<size_t>(totalSamples));

    for (int i = 0; i < totalSamples; i++) {
        sequencer.tick(synth);
        int mix = synth.mix() * gain;
        if (mix > 32767) {
            mix = 32767;
        } else if (mix < -32768) {
            mix = -32768;
        }
        samples[static_cast<size_t>(i)] = static_cast<int16_t>(mix);
    }

    return writeWav(path, samples);
}

void printUsage() {
    std::cerr
        << "usage: bleep_render song.bleep out.wav [--loops N] [--bars A-B] [--stems] [--gain N]\n";
}

} // namespace

int main(int argc, char* argv[]) {
    if (argc < 3) {
        printUsage();
        return 1;
    }

    const std::string inputPath = argv[1];
    const std::string outputPath = argv[2];
    int loops = 2;
    int firstBar = -1;
    int lastBar = -1;
    int gain = 11;
    bool stems = false;

    for (int i = 3; i < argc; i++) {
        const std::string arg = argv[i];
        if (arg == "--stems") {
            stems = true;
        } else if (arg == "--loops" && i + 1 < argc) {
            loops = std::max(1, std::atoi(argv[++i]));
        } else if (arg == "--gain" && i + 1 < argc) {
            gain = std::atoi(argv[++i]);
        } else if (arg == "--bars" && i + 1 < argc) {
            const std::string range = argv[++i];
            const size_t dash = range.find('-');
            if (dash == std::string::npos) {
                std::cerr << "bleep_render: --bars expects A-B\n";
                return 1;
            }
            firstBar = std::atoi(range.substr(0, dash).c_str()) - 1;
            lastBar = std::atoi(range.substr(dash + 1).c_str()) - 1;
        } else {
            std::cerr << "bleep_render: unknown argument " << arg << "\n";
            printUsage();
            return 1;
        }
    }

    std::ifstream input(inputPath, std::ios::binary);
    if (!input) {
        std::cerr << "bleep_render: cannot read " << inputPath << "\n";
        return 1;
    }
    const std::string text(
        (std::istreambuf_iterator<char>(input)),
        std::istreambuf_iterator<char>()
    );

    bleep::Song song;
    std::string error;
    if (!bleep::parseSong(text, song, error)) {
        std::cerr << "bleep_render: " << inputPath << ": " << error << "\n";
        return 1;
    }
    if (song.bars.empty()) {
        std::cerr << "bleep_render: " << inputPath << " has no bars\n";
        return 1;
    }
    if (firstBar < 0) {
        firstBar = 0;
        lastBar = static_cast<int>(song.bars.size()) - 1;
    }
    if (lastBar >= static_cast<int>(song.bars.size())) {
        lastBar = static_cast<int>(song.bars.size()) - 1;
    }
    if (firstBar > lastBar) {
        std::cerr << "bleep_render: empty bar range\n";
        return 1;
    }

    if (!render(song, outputPath, firstBar, lastBar, loops, gain, 0)) {
        return 1;
    }

    if (stems) {
        const std::string base = withoutWavExtension(outputPath);
        static const char* const names[] = { "lead", "harmony", "bass", "drums" };
        for (int channel = 0; channel < bleep::CHANNEL_COUNT; channel++) {
            const uint8_t muteMask = static_cast<uint8_t>(
                (1 << bleep::CHANNEL_COUNT) - 1
            ) & static_cast<uint8_t>(~(1 << channel));
            const std::string stemPath = base + "-" + names[channel] + ".wav";
            if (!render(song, stemPath, firstBar, lastBar, loops, gain, muteMask)) {
                return 1;
            }
        }
    }

    std::cout << "rendered " << outputPath
              << " (" << (lastBar - firstBar + 1) << " bars, "
              << loops << " loop" << (loops == 1 ? "" : "s") << ")\n";
    return 0;
}
