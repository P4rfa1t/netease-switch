#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ntv {

struct LyricWord {
    double time = 0;
    double end = 0;
    uint32_t first_char = 0;
    uint32_t last_char = 0;
};

struct LyricLine {
    double time = 0;
    double duration = 4.0;
    std::string text;
    std::string roman;
    std::string translation;
    std::vector<LyricWord> words;
};

std::vector<LyricLine> parseLyrics(std::string_view text, std::string_view translation = {},
                                  std::string_view roman = {});
uint32_t lyricHighlightEnd(const LyricLine &line, double position);

} // namespace ntv
