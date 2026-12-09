#include "local/lyrics.hpp"

#include <taglib/fileref.h>
#include <taglib/id3v2tag.h>
#include <taglib/mpegfile.h>
#include <taglib/synchronizedlyricsframe.h>
#include <taglib/tfile.h>
#include <taglib/tpropertymap.h>
#include <taglib/tstring.h>
#include <taglib/tstringlist.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "youtube/innertube.hpp"

namespace resona {

namespace {

bool looksLikeLrc(const std::string& text) {
    for (size_t i = 0; i + 1 < text.size(); ++i) {
        if (text[i] == '[' && text[i + 1] >= '0' && text[i + 1] <= '9') return true;
    }
    return false;
}

std::string readFile(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return {};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

CachedLyrics fromText(const std::string& text) {
    CachedLyrics lyrics;
    if (text.empty()) return lyrics;
    if (looksLikeLrc(text)) {
        lyrics.synced = parseLrc(text);
        for (const auto& line : lyrics.synced) {
            if (!lyrics.plain.empty()) lyrics.plain.push_back('\n');
            lyrics.plain += line.text;
        }
    }
    if (lyrics.synced.empty()) lyrics.plain = text;
    if (!lyrics.plain.empty() && lyrics.plain.back() == '\n') lyrics.plain.pop_back();
    return lyrics;
}

std::optional<std::string> sidecarText(const std::filesystem::path& location) {
    const std::filesystem::path base = location.parent_path() / location.stem();
    const char* exts[] = {".lrc", ".LRC", ".Lyrics", ".txt"};
    for (const char* ext : exts) {
        const auto path = std::filesystem::path(base.string() + ext);
        if (std::filesystem::exists(path)) {
            std::string text = readFile(path);
            if (!text.empty()) return text;
        }
    }
    return std::nullopt;
}

std::optional<CachedLyrics> embeddedSylt(const std::filesystem::path& location) {
    TagLib::FileRef ref(location.c_str());
    if (ref.isNull() || ref.file() == nullptr) return std::nullopt;
    auto* mpeg = dynamic_cast<TagLib::MPEG::File*>(ref.file());
    if (!mpeg) return std::nullopt;
    auto* tag = mpeg->ID3v2Tag(false);
    if (!tag) return std::nullopt;
    const auto& frames = tag->frameListMap();
    const auto it = frames.find(TagLib::ByteVector("SYLT"));
    if (it == frames.end()) return std::nullopt;
    CachedLyrics lyrics;
    for (auto* frame : it->second) {
        auto* sylt = dynamic_cast<TagLib::ID3v2::SynchronizedLyricsFrame*>(frame);
        if (!sylt) continue;
        for (const auto& entry : sylt->synchedText()) {
            std::string text = entry.text.to8Bit(true);
            if (text.empty()) continue;
            lyrics.synced.push_back({static_cast<int64_t>(entry.time), std::move(text)});
        }
    }
    if (lyrics.synced.empty()) return std::nullopt;
    std::stable_sort(lyrics.synced.begin(), lyrics.synced.end(),
                     [](const LyricsLine& a, const LyricsLine& b) { return a.timestampMs < b.timestampMs; });
    for (const auto& line : lyrics.synced) {
        if (!lyrics.plain.empty()) lyrics.plain.push_back('\n');
        lyrics.plain += line.text;
    }
    return lyrics;
}

std::optional<std::string> embeddedText(const std::filesystem::path& location) {
    TagLib::FileRef ref(location.c_str());
    if (ref.isNull() || ref.file() == nullptr) return std::nullopt;
    const TagLib::PropertyMap props = ref.properties();
    for (auto it = props.begin(); it != props.end(); ++it) {
        const std::string key = it->first.to8Bit(true);
        if (key != "LYRICS" && key.rfind("LYRICS:", 0) != 0) continue;
        for (const auto& value : it->second) {
            const std::string text = value.to8Bit(true);
            if (!text.empty()) return text;
        }
    }
    return std::nullopt;
}

}  // namespace

std::optional<CachedLyrics> loadLocalLyrics(const std::string& location) {
    if (location.empty()) return std::nullopt;
    const std::filesystem::path path(location);

    if (auto sidecar = sidecarText(path)) {
        CachedLyrics lyrics = fromText(*sidecar);
        if (!lyrics.synced.empty() || !lyrics.plain.empty()) return lyrics;
    }
    if (auto sylt = embeddedSylt(path)) {
        if (!sylt->synced.empty() || !sylt->plain.empty()) return sylt;
    }
    if (auto embedded = embeddedText(path)) {
        CachedLyrics lyrics = fromText(*embedded);
        if (!lyrics.synced.empty() || !lyrics.plain.empty()) return lyrics;
    }
    return std::nullopt;
}

// ---------------------------------------------------------------------------
// Latin transliteration (romanization) for Hindi/Arabic/Russian lyric lines
// ---------------------------------------------------------------------------

namespace {

std::vector<uint32_t> decodeUtf8(const std::string& s) {
    std::vector<uint32_t> out;
    out.reserve(s.size());
    size_t i = 0;
    while (i < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        uint32_t cp = 0;
        int len = 1;
        if (c < 0x80) {
            cp = c;
        } else if ((c & 0xE0) == 0xC0) {
            cp = c & 0x1F;
            len = 2;
        } else if ((c & 0xF0) == 0xE0) {
            cp = c & 0x0F;
            len = 3;
        } else if ((c & 0xF8) == 0xF0) {
            cp = c & 0x07;
            len = 4;
        } else {
            out.push_back(0xFFFD);
            ++i;
            continue;
        }
        if (i + static_cast<size_t>(len) > s.size()) {
            out.push_back(0xFFFD);
            break;
        }
        bool ok = true;
        for (int k = 1; k < len; ++k) {
            const unsigned char cc = static_cast<unsigned char>(s[i + k]);
            if ((cc & 0xC0) != 0x80) {
                ok = false;
                break;
            }
            cp = (cp << 6) | (cc & 0x3F);
        }
        out.push_back(ok ? cp : 0xFFFD);
        i += static_cast<size_t>(len);
    }
    return out;
}

void appendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

bool inRange(uint32_t cp, uint32_t lo, uint32_t hi) { return cp >= lo && cp <= hi; }

// --- Devanagari (Hindi / Hinglish) ---

const std::unordered_map<uint32_t, const char*>& devaConsonants() {
    static const std::unordered_map<uint32_t, const char*> m = {
        {0x0915, "k"},   {0x0916, "kh"},  {0x0917, "g"},   {0x0918, "gh"},  {0x0919, "ng"},
        {0x091A, "ch"},  {0x091B, "chh"}, {0x091C, "j"},   {0x091D, "jh"},  {0x091E, "ny"},
        {0x091F, "T"},   {0x0920, "Th"},  {0x0921, "D"},   {0x0922, "Dh"},  {0x0923, "N"},
        {0x0924, "t"},   {0x0925, "th"},  {0x0926, "d"},   {0x0927, "dh"},  {0x0928, "n"},
        {0x0929, "n"},   {0x092A, "p"},   {0x092B, "ph"},  {0x092C, "b"},   {0x092D, "bh"},
        {0x092E, "m"},   {0x092F, "y"},   {0x0930, "r"},   {0x0931, "r"},   {0x0932, "l"},
        {0x0933, "l"},   {0x0934, "l"},   {0x0935, "v"},   {0x0936, "sh"},  {0x0937, "Sh"},
        {0x0938, "s"},   {0x0939, "h"},   {0x0958, "q"},   {0x0959, "kh"},  {0x095A, "gh"},
        {0x095B, "z"},   {0x095C, "R"},   {0x095D, "Rh"},  {0x095E, "f"},   {0x095F, "y"},
    };
    return m;
}

const std::unordered_map<uint32_t, const char*>& devaMatras() {
    static const std::unordered_map<uint32_t, const char*> m = {
        {0x093E, "aa"}, {0x093F, "i"},  {0x0940, "ii"}, {0x0941, "u"},  {0x0942, "uu"},
        {0x0943, "ri"}, {0x0944, "ri"}, {0x0945, "e"},  {0x0946, "e"},  {0x0947, "e"},
        {0x0948, "ai"}, {0x0949, "o"},  {0x094A, "o"},  {0x094B, "o"},  {0x094C, "au"},
    };
    return m;
}

const std::unordered_map<uint32_t, const char*>& devaVowels() {
    static const std::unordered_map<uint32_t, const char*> m = {
        {0x0905, "a"},  {0x0906, "aa"}, {0x0907, "i"},  {0x0908, "ii"}, {0x0909, "u"},
        {0x090A, "uu"}, {0x090B, "ri"}, {0x090C, "li"}, {0x090D, "e"},  {0x090E, "e"},
        {0x090F, "e"},  {0x0910, "ai"}, {0x0911, "o"},  {0x0912, "o"},  {0x0913, "o"},
        {0x0914, "au"}, {0x0904, "a"},
    };
    return m;
}

const std::unordered_map<uint32_t, const char*>& devaMisc() {
    static const std::unordered_map<uint32_t, const char*> m = {
        {0x0901, "m"},   {0x0902, "m"},  {0x0903, "h"},   {0x0950, "om"},
        {0x0964, "."},   {0x0965, ".."}, {0x093D, "'"},   {0x093C, ""},
        {0x09BC, ""},
    };
    return m;
}

std::string transliterateDevanagari(const std::vector<uint32_t>& cps) {
    std::string out;
    bool pending = false;  // a consonant awaiting its vowel
    uint32_t lastCons = 0;
    for (uint32_t cp : cps) {
        if (auto it = devaConsonants().find(cp); it != devaConsonants().end()) {
            if (pending) out += "a";
            out += it->second;
            pending = true;
            lastCons = cp;
        } else if (cp == 0x094D) {  // virama: cluster continues, no inherent vowel
            pending = false;
        } else if (auto it = devaMatras().find(cp); it != devaMatras().end()) {
            // Hinglish convention: या reads "ya" (duniya, kya) not "yaa"
            if (cp == 0x093E && lastCons == 0x092F) {
                out += "a";
            } else {
                out += it->second;
            }
            pending = false;
        } else if (auto it = devaVowels().find(cp); it != devaVowels().end()) {
            if (pending) out += "a";
            out += it->second;
            pending = false;
        } else {
            if (pending) out += "a";
            pending = false;
            if (auto it = devaMisc().find(cp); it != devaMisc().end()) {
                out += it->second;
            } else {
                appendUtf8(out, cp);
            }
        }
    }
    if (pending) out += "a";
    return out;
}

// --- Cyrillic (Russian) ---

const std::unordered_map<uint32_t, const char*>& cyrillicMap() {
    static const std::unordered_map<uint32_t, const char*> m = {
        {0x0430, "a"},  {0x0431, "b"},   {0x0432, "v"},  {0x0433, "g"},   {0x0434, "d"},
        {0x0435, "e"},  {0x0451, "yo"},  {0x0436, "zh"}, {0x0437, "z"},   {0x0438, "i"},
        {0x0439, "y"},  {0x043A, "k"},   {0x043B, "l"},  {0x043C, "m"},   {0x043D, "n"},
        {0x043E, "o"},  {0x043F, "p"},   {0x0440, "r"},  {0x0441, "s"},   {0x0442, "t"},
        {0x0443, "u"},  {0x0444, "f"},   {0x0445, "kh"}, {0x0446, "ts"},  {0x0447, "ch"},
        {0x0448, "sh"}, {0x0449, "shch"},{0x044A, ""},   {0x044B, "y"},   {0x044C, ""},
        {0x044D, "e"},  {0x044E, "yu"},  {0x044F, "ya"}, {0x0456, "i"},   {0x0457, "yi"},
        {0x0454, "ye"}, {0x0491, "g"},   {0x045E, "u"},
    };
    return m;
}

std::string transliterateCyrillic(const std::vector<uint32_t>& cps) {
    std::string out;
    for (uint32_t cp : cps) {
        bool upper = false;
        uint32_t key = cp;
        if (cp >= 0x0410 && cp <= 0x042F) {  // А..Я
            key = cp + 0x20;
            upper = true;
        } else if (cp == 0x0401) {  // Ё
            key = 0x0451;
            upper = true;
        } else if (cp >= 0x0400 && cp <= 0x040F) {  // Ѐ..Џ
            key = cp + 0x50;
            upper = true;
        }
        if (auto it = cyrillicMap().find(key); it != cyrillicMap().end()) {
            std::string t = it->second;
            if (upper && !t.empty()) t[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(t[0])));
            out += t;
        } else {
            appendUtf8(out, cp);
        }
    }
    return out;
}

// --- Arabic ---

const std::unordered_map<uint32_t, const char*>& arabicMap() {
    static const std::unordered_map<uint32_t, const char*> m = {
        {0x0621, "'"},  {0x0622, "aa"}, {0x0623, "a"},  {0x0624, "'"},  {0x0625, "i"},
        {0x0626, "'"},  {0x0627, "a"},  {0x0628, "b"},  {0x0629, "a"},  {0x062A, "t"},
        {0x062B, "th"}, {0x062C, "j"},  {0x062D, "h"},  {0x062E, "kh"}, {0x062F, "d"},
        {0x0630, "th"}, {0x0631, "r"},  {0x0632, "z"},  {0x0633, "s"},  {0x0634, "sh"},
        {0x0635, "s"},  {0x0636, "d"},  {0x0637, "t"},  {0x0638, "z"},  {0x0639, "'"},
        {0x063A, "gh"}, {0x0640, ""},   {0x0641, "f"},  {0x0642, "q"},  {0x0643, "k"},
        {0x0644, "l"},  {0x0645, "m"},  {0x0646, "n"},  {0x0647, "h"},  {0x0648, "w"},
        {0x0649, "a"},  {0x064A, "y"},  {0x064B, "an"}, {0x064C, "un"}, {0x064D, "in"},
        {0x064E, "a"},  {0x064F, "u"},  {0x0650, "i"},  {0x0652, ""},   {0x0670, "a"},
        {0x0660, "0"},  {0x0661, "1"},  {0x0662, "2"},  {0x0663, "3"},  {0x0664, "4"},
        {0x0665, "5"},  {0x0666, "6"},  {0x0667, "7"},  {0x0668, "8"},  {0x0669, "9"},
        {0x06F0, "0"},  {0x06F1, "1"},  {0x06F2, "2"},  {0x06F3, "3"},  {0x06F4, "4"},
        {0x06F5, "5"},  {0x06F6, "6"},  {0x06F7, "7"},  {0x06F8, "8"},  {0x06F9, "9"},
        // Lam-alef ligatures in presentation forms
        {0xFEF5, "la"}, {0xFEF6, "la"}, {0xFEF7, "la"}, {0xFEF8, "la"},
        {0xFEF9, "la"}, {0xFEFA, "la"}, {0xFEFB, "la"}, {0xFEFC, "la"},
    };
    return m;
}

std::string transliterateArabic(const std::vector<uint32_t>& cps, bool heuristic) {
    std::string out;
    bool prevConsonant = false;
    for (size_t i = 0; i < cps.size(); ++i) {
        const uint32_t cp = cps[i];
        if (cp == 0x0651) {  // shadda: double previous Latin letter
            if (!out.empty() && (static_cast<unsigned char>(out.back()) & 0x80) == 0 &&
                std::isalpha(static_cast<unsigned char>(out.back()))) {
                out.push_back(out.back());
            }
            continue;
        }
        // lam + alef sequences -> "la"
        if (cp == 0x0644 && i + 1 < cps.size() &&
            (cps[i + 1] == 0x0622 || cps[i + 1] == 0x0623 || cps[i + 1] == 0x0625 ||
             cps[i + 1] == 0x0627)) {
            if (heuristic && prevConsonant) out += "a";
            out += "la";
            prevConsonant = false;
            ++i;
            continue;
        }
        if (auto it = arabicMap().find(cp); it != arabicMap().end()) {
            const std::string tok = it->second;
            const bool vowelTok =
                tok.empty() || tok[0] == 'a' || tok[0] == 'i' || tok[0] == 'u' || tok[0] == 'e' ||
                std::isdigit(static_cast<unsigned char>(tok[0]));
            // Undiacritized lyrics: insert a schwa between adjacent consonants so the
            // output reads (mrhba -> marhaba) instead of a bare consonant skeleton.
            if (heuristic && prevConsonant && !vowelTok) out += "a";
            out += tok;
            if (!tok.empty()) prevConsonant = !vowelTok || tok.back() == 'n';
        } else {
            appendUtf8(out, cp);
            prevConsonant = false;
        }
    }
    return out;
}

bool hasArabicHarakat(const std::vector<uint32_t>& cps) {
    for (uint32_t cp : cps) {
        if (inRange(cp, 0x064B, 0x0652) || cp == 0x0670) return true;
    }
    return false;
}

}  // namespace

std::string transliterateToLatin(const std::string& utf8) {
    if (utf8.empty()) return utf8;
    bool hasHigh = false;
    for (unsigned char c : utf8) {
        if (c >= 0x80) {
            hasHigh = true;
            break;
        }
    }
    if (!hasHigh) return utf8;

    const std::vector<uint32_t> cps = decodeUtf8(utf8);
    size_t deva = 0, cyr = 0, arab = 0;
    for (uint32_t cp : cps) {
        if (inRange(cp, 0x0900, 0x097F)) ++deva;
        else if (inRange(cp, 0x0400, 0x052F)) ++cyr;
        else if (inRange(cp, 0x0600, 0x06FF) || inRange(cp, 0x0750, 0x077F) ||
                 inRange(cp, 0x08A0, 0x08FF) || inRange(cp, 0xFB50, 0xFDFF) ||
                 inRange(cp, 0xFE70, 0xFEFF))
            ++arab;
    }
    if (deva == 0 && cyr == 0 && arab == 0) return utf8;
    if (deva >= cyr && deva >= arab) return transliterateDevanagari(cps);
    if (cyr >= arab) return transliterateCyrillic(cps);
    return transliterateArabic(cps, !hasArabicHarakat(cps));
}

}  // namespace resona
