#include "textedit.hpp"

#include <algorithm>
#include <cctype>

namespace gf {

size_t utf8Prev(const std::string& s, size_t pos) {
    if (pos == 0) return 0;
    size_t i = std::min(pos, s.size()) - 1;
    while (i > 0 && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) --i;
    return i;
}
size_t utf8Next(const std::string& s, size_t pos) {
    if (pos >= s.size()) return s.size();
    size_t i = pos + 1;
    while (i < s.size() && (static_cast<unsigned char>(s[i]) & 0xC0) == 0x80) ++i;
    return i;
}

static bool isWordChar(unsigned char c) { return std::isalnum(c) || c >= 0x80 || c == '_' || c == '#'; }

static size_t wordLeft(const std::string& s, size_t pos) {
    while (pos > 0 && !isWordChar(static_cast<unsigned char>(s[pos - 1]))) pos = utf8Prev(s, pos);
    while (pos > 0 && isWordChar(static_cast<unsigned char>(s[pos - 1]))) pos = utf8Prev(s, pos);
    return pos;
}
static size_t wordRight(const std::string& s, size_t pos) {
    while (pos < s.size() && !isWordChar(static_cast<unsigned char>(s[pos]))) pos = utf8Next(s, pos);
    while (pos < s.size() && isWordChar(static_cast<unsigned char>(s[pos]))) pos = utf8Next(s, pos);
    return pos;
}

void TextEdit::reset(const std::string& s) {
    caret = anchor = s.size();
    undo.clear();
}

void TextEdit::clamp(const std::string& s) {
    auto fix = [&](size_t& p) {
        if (p > s.size()) p = s.size();
        while (p > 0 && p < s.size() && (static_cast<unsigned char>(s[p]) & 0xC0) == 0x80) --p;
    };
    fix(caret);
    fix(anchor);
}

static void remember(TextEdit& e, const std::string& s) {
    if (e.undo.empty() || e.undo.back() != s) e.undo.push_back(s);
    if (e.undo.size() > 100) e.undo.erase(e.undo.begin());
}

void TextEdit::insert(std::string& s, const std::string& ins, size_t maxBytes) {
    clamp(s);
    if (ins.empty() && !hasSelection()) return;
    remember(*this, s);
    if (hasSelection()) { s.erase(selStart(), selEnd() - selStart()); caret = anchor = std::min(caret, anchor); }
    std::string add = ins;
    if (s.size() + add.size() > maxBytes) {   // cut at a character boundary so the text stays valid UTF-8
        size_t room = maxBytes > s.size() ? maxBytes - s.size() : 0;
        while (room > 0 && room < add.size() && (static_cast<unsigned char>(add[room]) & 0xC0) == 0x80) --room;
        add.resize(room);
    }
    s.insert(caret, add);
    caret = anchor = caret + add.size();
}

void TextEdit::backspace(std::string& s, bool word) {
    clamp(s);
    if (hasSelection()) { remember(*this, s); s.erase(selStart(), selEnd() - selStart()); caret = anchor = std::min(caret, anchor); return; }
    if (caret == 0) return;
    remember(*this, s);
    const size_t to = word ? wordLeft(s, caret) : utf8Prev(s, caret);
    s.erase(to, caret - to);
    caret = anchor = to;
}

void TextEdit::del(std::string& s, bool word) {
    clamp(s);
    if (hasSelection()) { remember(*this, s); s.erase(selStart(), selEnd() - selStart()); caret = anchor = std::min(caret, anchor); return; }
    if (caret >= s.size()) return;
    remember(*this, s);
    const size_t to = word ? wordRight(s, caret) : utf8Next(s, caret);
    s.erase(caret, to - caret);
    anchor = caret;
}

void TextEdit::left(const std::string& s, bool extend, bool word) {
    clamp(s);
    if (!extend && hasSelection()) { caret = anchor = selStart(); return; }
    caret = word ? wordLeft(s, caret) : utf8Prev(s, caret);
    if (!extend) anchor = caret;
}

void TextEdit::right(const std::string& s, bool extend, bool word) {
    clamp(s);
    if (!extend && hasSelection()) { caret = anchor = selEnd(); return; }
    caret = word ? wordRight(s, caret) : utf8Next(s, caret);
    if (!extend) anchor = caret;
}

void TextEdit::home(bool extend) { caret = 0; if (!extend) anchor = 0; }
void TextEdit::end(const std::string& s, bool extend) { caret = s.size(); if (!extend) anchor = caret; }
void TextEdit::selectAll(const std::string& s) { anchor = 0; caret = s.size(); }

void TextEdit::selectWordAt(const std::string& s, size_t pos) {
    pos = std::min(pos, s.size());
    size_t a = pos, b = pos;
    while (a > 0 && isWordChar(static_cast<unsigned char>(s[a - 1]))) a = utf8Prev(s, a);
    while (b < s.size() && isWordChar(static_cast<unsigned char>(s[b]))) b = utf8Next(s, b);
    if (a == b) { a = 0; b = s.size(); }   // not on a word: take everything
    anchor = a;
    caret = b;
}

void TextEdit::setCaret(size_t pos, bool extend) {
    caret = pos;
    if (!extend) anchor = pos;
}

std::string TextEdit::cut(std::string& s) {
    clamp(s);
    const std::string out = selected(s);
    if (hasSelection()) { remember(*this, s); s.erase(selStart(), selEnd() - selStart()); caret = anchor = std::min(caret, anchor); }
    return out;
}

bool TextEdit::undoStep(std::string& s) {
    if (undo.empty()) return false;
    s = undo.back();
    undo.pop_back();
    caret = anchor = s.size();
    return true;
}

}  // namespace gf
