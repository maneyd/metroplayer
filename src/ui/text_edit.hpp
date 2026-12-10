#pragma once

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <string>

namespace resona::ui::metro {

// Caret/selection state for a single-line text field. Offsets are byte
// positions in the text and always land on UTF-8 codepoint boundaries.
struct TextEdit {
    std::size_t caret = 0;
    std::size_t anchor = 0;  // selection is [min(caret,anchor), max(caret,anchor))
};

namespace textedit_detail {

inline std::size_t nextBoundary(const std::string& s, std::size_t pos) {
    if (pos >= s.size()) return s.size();
    unsigned char c = static_cast<unsigned char>(s[pos]);
    std::size_t len = (c < 0x80) ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 1;
    return std::min(s.size(), pos + len);
}

inline std::size_t prevBoundary(const std::string& s, std::size_t pos) {
    if (pos == 0 || pos > s.size()) return 0;
    std::size_t p = pos - 1;
    while (p > 0 && (static_cast<unsigned char>(s[p]) & 0xC0) == 0x80) --p;
    return p;
}

inline std::size_t snapBoundary(const std::string& s, std::size_t pos) {
    pos = std::min(pos, s.size());
    while (pos > 0 && pos < s.size() && (static_cast<unsigned char>(s[pos]) & 0xC0) == 0x80) --pos;
    return pos;
}

// 0 = whitespace, 1 = word char (alnum/_/non-ASCII), 2 = punctuation/symbol
inline int charClass(const std::string& s, std::size_t pos) {
    if (pos >= s.size()) return 0;
    unsigned char c = static_cast<unsigned char>(s[pos]);
    if (c < 0x80) {
        if (std::isspace(c)) return 0;
        if (std::isalnum(c) || c == '_') return 1;
        return 2;
    }
    return 1;
}

}  // namespace textedit_detail

inline void clamp(TextEdit& e, const std::string& s) {
    e.caret = textedit_detail::snapBoundary(s, e.caret);
    e.anchor = textedit_detail::snapBoundary(s, e.anchor);
}

inline void setEnd(TextEdit& e, const std::string& s) {
    e.caret = e.anchor = s.size();
}

inline std::size_t selBegin(const TextEdit& e) { return std::min(e.caret, e.anchor); }
inline std::size_t selEnd(const TextEdit& e) { return std::max(e.caret, e.anchor); }
inline bool hasSelection(const TextEdit& e) { return e.caret != e.anchor; }

inline std::string selectedText(const std::string& s, const TextEdit& e) {
    TextEdit copy = e;
    clamp(copy, s);
    return s.substr(selBegin(copy), selEnd(copy) - selBegin(copy));
}

inline size_t wordLeftPos(const std::string& s, std::size_t pos) {
    using namespace textedit_detail;
    pos = snapBoundary(s, pos);
    while (pos > 0 && charClass(s, prevBoundary(s, pos)) == 0) pos = prevBoundary(s, pos);
    if (pos == 0) return 0;
    const int cls = charClass(s, prevBoundary(s, pos));
    while (pos > 0 && charClass(s, prevBoundary(s, pos)) == cls) pos = prevBoundary(s, pos);
    return pos;
}

inline size_t wordRightPos(const std::string& s, std::size_t pos) {
    using namespace textedit_detail;
    pos = snapBoundary(s, pos);
    while (pos < s.size() && charClass(s, pos) == 0) pos = nextBoundary(s, pos);
    if (pos >= s.size()) return s.size();
    const int cls = charClass(s, pos);
    while (pos < s.size() && charClass(s, pos) == cls) pos = nextBoundary(s, pos);
    return pos;
}

inline bool eraseRange(std::string& s, TextEdit& e, std::size_t begin, std::size_t end) {
    clamp(e, s);
    begin = textedit_detail::snapBoundary(s, begin);
    end = textedit_detail::snapBoundary(s, end);
    if (begin > end) std::swap(begin, end);
    if (begin == end) return false;
    s.erase(begin, end - begin);
    e.caret = e.anchor = begin;
    return true;
}

inline bool eraseSelection(std::string& s, TextEdit& e) {
    clamp(e, s);
    if (!hasSelection(e)) return false;
    return eraseRange(s, e, selBegin(e), selEnd(e));
}

inline bool insertText(std::string& s, TextEdit& e, const std::string& inserted) {
    clamp(e, s);
    if (inserted.empty() && !hasSelection(e)) return false;
    const std::size_t begin = selBegin(e);
    if (hasSelection(e)) s.erase(selBegin(e), selEnd(e) - selBegin(e));
    s.insert(begin, inserted);
    e.caret = e.anchor = begin + inserted.size();
    return true;
}

inline bool backspace(std::string& s, TextEdit& e) {
    clamp(e, s);
    if (eraseSelection(s, e)) return true;
    if (e.caret == 0) return false;
    return eraseRange(s, e, textedit_detail::prevBoundary(s, e.caret), e.caret);
}

inline bool deleteForward(std::string& s, TextEdit& e) {
    clamp(e, s);
    if (eraseSelection(s, e)) return true;
    if (e.caret >= s.size()) return false;
    return eraseRange(s, e, e.caret, textedit_detail::nextBoundary(s, e.caret));
}

inline bool deleteWordLeft(std::string& s, TextEdit& e) {
    clamp(e, s);
    if (eraseSelection(s, e)) return true;
    const std::size_t target = wordLeftPos(s, e.caret);
    return eraseRange(s, e, target, e.caret);
}

inline bool deleteWordRight(std::string& s, TextEdit& e) {
    clamp(e, s);
    if (eraseSelection(s, e)) return true;
    const std::size_t target = wordRightPos(s, e.caret);
    return eraseRange(s, e, e.caret, target);
}

inline void moveLeft(const std::string& s, TextEdit& e, bool extend) {
    clamp(e, s);
    if (!extend && hasSelection(e)) {
        e.caret = e.anchor = selBegin(e);
        return;
    }
    e.caret = textedit_detail::prevBoundary(s, e.caret);
    if (!extend) e.anchor = e.caret;
}

inline void moveRight(const std::string& s, TextEdit& e, bool extend) {
    clamp(e, s);
    if (!extend && hasSelection(e)) {
        e.caret = e.anchor = selEnd(e);
        return;
    }
    e.caret = textedit_detail::nextBoundary(s, e.caret);
    if (!extend) e.anchor = e.caret;
}

inline void moveWordLeft(const std::string& s, TextEdit& e, bool extend) {
    clamp(e, s);
    e.caret = wordLeftPos(s, e.caret);
    if (!extend) e.anchor = e.caret;
}

inline void moveWordRight(const std::string& s, TextEdit& e, bool extend) {
    clamp(e, s);
    e.caret = wordRightPos(s, e.caret);
    if (!extend) e.anchor = e.caret;
}

inline void moveHome(TextEdit& e, bool extend) {
    e.caret = 0;
    if (!extend) e.anchor = 0;
}

inline void moveEnd(const std::string& s, TextEdit& e, bool extend) {
    e.caret = s.size();
    if (!extend) e.anchor = e.caret;
}

inline void selectAll(const std::string& s, TextEdit& e) {
    e.anchor = 0;
    e.caret = s.size();
}

inline bool clearAll(std::string& s, TextEdit& e) {
    if (s.empty()) {
        e.caret = e.anchor = 0;
        return false;
    }
    s.clear();
    e.caret = e.anchor = 0;
    return true;
}

}  // namespace resona::ui::metro
