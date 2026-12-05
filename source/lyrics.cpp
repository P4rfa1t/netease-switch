#include "lyrics.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <iterator>

#include "json.hpp"

namespace ntv {
namespace {

struct ParsedLine {
    double time = 0;
    double duration = 0;
    std::string text;
    std::vector<LyricWord> words;
};

bool parseInteger(std::string_view text, int &out) {
    if (text.empty()) return false;
    if (text.front() == '+') text.remove_prefix(1);
    if (text.empty()) return false;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), out);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size();
}

bool parseTimestamp(std::string_view tag, double &time) {
    const auto colon = tag.find(':');
    if (colon == tag.npos) return false;
    const auto dot = tag.find('.', colon + 1);
    int minutes = 0, seconds = 0;
    if (!parseInteger(tag.substr(0, colon), minutes) || minutes < 0 ||
        !parseInteger(tag.substr(colon + 1, dot == tag.npos ? tag.npos : dot - colon - 1), seconds) ||
        seconds < 0 || seconds > 59) return false;
    time = minutes * 60.0 + seconds;
    if (dot != tag.npos) {
        auto digits = tag.substr(dot + 1);
        if (digits.empty()) return false;
        double place = 0.1;
        for (const char digit : digits) {
            if (digit < '0' || digit > '9') return false;
            time += (digit - '0') * place;
            place *= 0.1;
        }
    }
    return true;
}

// Parse YRC word-timed line: [startMs,durMs](wStart,wDur,0)word...
bool parseYrcBracketLine(std::string_view line, ParsedLine &out) {
    if (line.size() < 5 || line.front() != '[') return false;
    const auto close = line.find(']');
    if (close == line.npos) return false;
    const auto header = line.substr(1, close - 1);
    const auto comma = header.find(',');
    if (comma == header.npos) return false;
    int start_ms = 0, dur_ms = 0;
    if (!parseInteger(header.substr(0, comma), start_ms) ||
        !parseInteger(header.substr(comma + 1), dur_ms) || start_ms < 0) {
        return false;
    }
    const auto body = line.substr(close + 1);
    size_t text_start = 0;
    uint32_t chars = 0;
    int word_start = -1, word_duration = 0;
    auto appendText = [&](std::string_view text) {
        if (text.empty()) return;
        const auto count = static_cast<uint32_t>(std::count_if(text.begin(), text.end(),
            [](unsigned char ch) { return (ch & 0xc0) != 0x80; }));
        if (word_start >= 0 && count && chars + count < UINT32_MAX) {
            const double time = word_start / 1000.0;
            out.words.push_back({time, time + word_duration / 1000.0, chars, chars + count});
        }
        chars += count;
        out.text.append(text);
    };
    for (size_t open = body.find('('); open != body.npos; open = body.find('(', open + 1)) {
        const auto end = body.find_first_of(")(", open + 1);
        if (end == body.npos || body[end] != ')') continue;
        const auto mark = body.substr(open + 1, end - open - 1);
        const auto first = mark.find(',');
        if (first == mark.npos) continue;
        const auto second = mark.find(',', first + 1);
        int time = 0, duration = 0, flags = 0;
        if (second == mark.npos || !parseInteger(mark.substr(0, first), time) ||
            !parseInteger(mark.substr(first + 1, second - first - 1), duration) ||
            !parseInteger(mark.substr(second + 1), flags) || time < 0 || duration < 0) continue;
        appendText(body.substr(text_start, open - text_start));
        word_start = time;
        word_duration = duration;
        text_start = end + 1;
        open = end;
    }
    appendText(body.substr(text_start));
    if (out.text.empty()) return false;
    out.time = start_ms / 1000.0;
    out.duration = dur_ms > 0 ? dur_ms / 1000.0 : 4.0;
    return true;
}

// Parse YRC JSON metadata line: {"t":0,"c":[{"tx":"作词: "},{"tx":"..."}]}
bool parseYrcJsonLine(std::string_view line, ParsedLine &out) {
    if (line.size() < 2 || line.front() != '{') return false;
    auto j = nlohmann::json::parse(line.begin(), line.end(), nullptr, false);
    if (!j.is_object() || !j.contains("c") || !j["c"].is_array()) return false;
    double time_ms = 0;
    if (j.contains("t") && j["t"].is_number()) time_ms = j["t"].get<double>();
    std::string text;
    for (const auto &seg : j["c"]) {
        if (seg.is_object() && seg.contains("tx") && seg["tx"].is_string()) {
            text += seg["tx"].get<std::string>();
        }
    }
    if (text.empty()) return false;
    out.time = std::max(0.0, time_ms / 1000.0);
    out.duration = 4.0;
    out.text = std::move(text);
    return true;
}

std::vector<ParsedLine> parseLyricText(std::string_view raw) {
    std::vector<ParsedLine> result;
    std::vector<double> times;
    int offset = 0;
    if (raw.substr(0, 3) == "\xef\xbb\xbf") raw.remove_prefix(3);
    while (!raw.empty()) {
        const auto eol = raw.find('\n');
        auto line = raw.substr(0, eol);
        raw.remove_prefix(eol == raw.npos ? raw.size() : eol + 1);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) {
            line.remove_suffix(1);
        }
        if (line.empty()) continue;

        ParsedLine yrc;
        if (line.front() == '{') {
            if (parseYrcJsonLine(line, yrc)) result.push_back(std::move(yrc));
            continue;
        }
        if (parseYrcBracketLine(line, yrc)) {
            result.push_back(std::move(yrc));
            continue;
        }

        times.clear();
        while (!line.empty() && line.front() == '[') {
            const auto end = line.find(']');
            if (end == line.npos) break;
            const auto tag = line.substr(1, end - 1);
            double time = 0;
            if (tag.substr(0, 7) == "offset:") parseInteger(tag.substr(7), offset);
            else if (parseTimestamp(tag, time)) times.push_back(time);
            else if (!times.empty()) break;
            line.remove_prefix(end + 1);
        }
        while (!line.empty() && (line.front() == ' ' || line.front() == '\t')) line.remove_prefix(1);
        if (!line.empty() && line.front() != '{') {
            for (double time : times) {
                result.push_back({time, 0.0, std::string(line), {}});
            }
        }
    }
    const double adjustment = offset / 1000.0;
    for (auto &line : result) {
        line.time = std::max(0.0, line.time - adjustment);
        for (auto &word : line.words) {
            word.time = std::max(0.0, word.time - adjustment);
            word.end = std::max(word.time, word.end - adjustment);
        }
    }
    std::stable_sort(result.begin(), result.end(),
                     [](const ParsedLine &a, const ParsedLine &b) { return a.time < b.time; });
    // Infer missing line durations from next line delta (clamped to 0.5..30s)
    for (size_t i = 0; i < result.size(); ++i) {
        if (result[i].duration <= 0.0) {
            if (i + 1 < result.size()) {
                const double delta = result[i + 1].time - result[i].time;
                result[i].duration = (delta > 0.2 && delta < 30.0) ? delta : 4.0;
            } else {
                result[i].duration = 4.0;
            }
        }
    }
    return result;
}

std::string closestText(const std::vector<ParsedLine> &lines, double time) {
    auto next = std::lower_bound(lines.begin(), lines.end(), time,
                                 [](const ParsedLine &line, double t) { return line.time < t; });
    auto closest = next;
    if (next != lines.begin()) {
        auto previous = std::prev(next);
        if (next == lines.end() || time - previous->time < next->time - time) closest = previous;
    }
    return closest != lines.end() && std::abs(closest->time - time) <= 0.5 ? closest->text : std::string();
}

} // namespace

std::vector<LyricLine> parseLyrics(std::string_view text, std::string_view translation, std::string_view roman) {
    auto lines = parseLyricText(text);
    const auto translations = parseLyricText(translation);
    const auto romanizations = parseLyricText(roman);
    std::vector<LyricLine> result;
    result.reserve(lines.size());
    for (auto &line : lines) {
        auto translated = closestText(translations, line.time);
        auto romanized = closestText(romanizations, line.time);
        if (translated == line.text) translated.clear();
        if (romanized == line.text) romanized.clear();
        result.push_back({line.time, line.duration, std::move(line.text),
                          std::move(romanized), std::move(translated), std::move(line.words)});
    }
    return result;
}

uint32_t lyricHighlightEnd(const LyricLine &line, double position) {
    uint32_t end = 0;
    for (const auto &word : line.words) {
        if (position >= word.end) end = std::max(end, word.last_char);
        else if (position >= word.time) {
            const auto count = word.last_char - word.first_char;
            const auto progress = (position - word.time) / (word.end - word.time);
            end = std::max(end, word.first_char + 1 + static_cast<uint32_t>(progress * (count - 1)));
        }
    }
    return end;
}

} // namespace ntv
