// Editing state for a single-line text box: caret, selection and undo, on top of a UTF-8 string owned by the caller.
// Platform-free so it can be unit tested. The UI feeds it key events (typing, arrows, Home/End, Delete, Ctrl+A/X/Z ...).
#pragma once
#include <string>
#include <vector>

namespace gf {

struct TextEdit {
    size_t caret = 0;    // byte offset, always on a character boundary
    size_t anchor = 0;   // other end of the selection (== caret when nothing is selected)
    std::vector<std::string> undo;   // earlier versions of the text, newest last

    bool hasSelection() const { return caret != anchor; }
    size_t selStart() const { return caret < anchor ? caret : anchor; }
    size_t selEnd() const { return caret < anchor ? anchor : caret; }
    std::string selected(const std::string& s) const { return hasSelection() ? s.substr(selStart(), selEnd() - selStart()) : std::string(); }

    void reset(const std::string& s);          // caret at the end, nothing selected, history cleared
    void clamp(const std::string& s);          // keep caret/anchor valid after the text was changed from outside
    void insert(std::string& s, const std::string& ins, size_t maxBytes);   // replaces the selection
    void backspace(std::string& s, bool word);
    void del(std::string& s, bool word);
    void left(const std::string& s, bool extend, bool word);
    void right(const std::string& s, bool extend, bool word);
    void home(bool extend);
    void end(const std::string& s, bool extend);
    void selectAll(const std::string& s);
    void selectWordAt(const std::string& s, size_t pos);
    void setCaret(size_t pos, bool extend);
    std::string cut(std::string& s);           // removes and returns the selection
    bool undoStep(std::string& s);             // false when there is nothing to undo
};

size_t utf8Prev(const std::string& s, size_t pos);   // start of the character before pos
size_t utf8Next(const std::string& s, size_t pos);   // start of the character after pos

}  // namespace gf
