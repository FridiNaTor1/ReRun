#pragma once
// The keyboard to write a name with (0x44980): letters, a space, back and done.
#include <SDL.h>
#include <string>

#include "shell/hands.h"
#include "shell/page.h"

namespace rerun::shell {

class Keyboard {
public:
    // What is written, and with it which letters there are: only what the game or the server (rules.rs) takes. Profile and Chat have
    // the original's keys with a space; the others, which know no space, have ours
    enum class Field : uint8_t { Profile, Chat, Name, NewName, Password, RoomPassword };
    enum class Act : uint8_t { None, Done, Leave };

    explicit Keyboard(Context& context) : c(context) {}
    void open(Field field);  // empty
    // What somebody's hands have pressed since `before`; x, y: the top left corner, for a tap on it or on the foot of its page
    Act step(const Hands& now, const Hands& before, float x, float y);
    Act tap(float x, float y);  // in its own coordinates
    enum class Edit : uint8_t { Ignore, Handled, Submit };
    Edit event(const SDL_Event& event);
    void insert(std::string_view text);
    void draw(Canvas& canvas, float x, float y, std::string_view title = {}) const;
    void drawFoot(Canvas& canvas, const std::string& send) const;  // the buttons below it on a page of its own
    float height() const { return kHigh * static_cast<float>(ours() ? 7 : 6); }
    bool refused() const { return refused_; }  // it was sent, but it cannot be right

    std::string name;

private:
    static constexpr float kHigh = 31;
    enum class Key : uint8_t { None, Letter, Back, Layer, Done };
    struct Place {
        Key key = Key::None;
        char letter = 0;
        float width = 29;
    };
    bool ours() const { return field_ >= Field::Name; }
    bool hidden() const { return field_ >= Field::Password; }
    int layers() const { return field_ == Field::NewName ? 2 : 3; }
    const char* nextLayer() const;
    bool takes(uint32_t letter) const;
    size_t limit() const;
    size_t used() const;
    bool complete() const;
    void changeLayer();
    void erase();
    bool send();
    Act press();
    bool point(float x, float y);
    void move(int way, bool vertical);
    Place at(int row, int column) const;
    int rows() const { return ours() ? 5 : 4; }
    int columns(int row) const { return ours() ? (row == 4 ? 3 : 9) : row == 0 ? 9 : 7; }

    Context& c;
    Field field_ = Field::Profile;
    int layer_ = 0;
    int row_ = 0, column_ = 0, kept_ = 0;  // kept: the column that is come back to
    int held_ = 0;                         // steps, of the stick or the arrows
    long typed_ = -1;                      // the step of the last letter by its key: a password shows it for a moment
    bool refused_ = false;
    uint32_t sound_ = 1;
};

}  // namespace rerun::shell
