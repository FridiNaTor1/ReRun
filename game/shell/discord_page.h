#pragma once
// "Join our Discord!": the link as a code for a phone's camera and in plain letters, and a button that opens it on this machine.
#include <array>
#include <cstdint>
#include <string>

#include "shell/hands.h"
#include "shell/items.h"

namespace rerun::shell {

constexpr const char* kDiscord = "https://discord.gg/yAqEFXQV2f";
// The QR code of kDiscord, version 4 with the most error correction (H): a row each, its left module is bit 32
constexpr size_t kCodeSize = 33;
extern const std::array<uint64_t, kCodeSize> kDiscordCode;
// The code as a sheet of paper on a steel plate, an .svg (art/drawing.h). A module is 1 wide, the first one is kCodeEdge from the left and from the top
constexpr float kCodeEdge = 7, kCodeSheet = kCodeSize + 2 * kCodeEdge;
constexpr size_t kCodeSign = 4;  // modules on each side of the middle one that are under the explosion
std::string codeDrawing();

class DiscordPage : public ListPage {
public:
    explicit DiscordPage(Context& context);
    bool step(const std::array<Hands, kSeats>& hands, const std::array<Hands, kSeats>& before);  // true: away from it
    void draw(Canvas& canvas, double now) const override;

protected:
    void onPress(size_t player, bool accept) override;

private:
    bool leaves_ = false;
};

}  // namespace rerun::shell
