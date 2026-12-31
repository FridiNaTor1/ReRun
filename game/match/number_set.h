#pragma once
// Any whole numbers from 0 up, as few or as many as a list has: the weapons that are switched off, or locked.
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace rerun::match {

class NumberSet {
public:
    NumberSet() = default;
    // Bit n of word w is the number 32 w + n. The original's lists are one such word
    explicit NumberSet(std::vector<uint32_t> words) : words_(std::move(words)) { shorten(); }

    bool has(size_t number) const { return number / 32 < words_.size() && words_[number / 32] >> number % 32 & 1; }
    void set(size_t number, bool in) {
        if (number / 32 >= words_.size()) words_.resize(number / 32 + 1);
        uint32_t& word = words_[number / 32];
        word = in ? word | 1u << number % 32 : word & ~(1u << number % 32);
        shorten();
    }
    bool empty() const { return words_.empty(); }
    const std::vector<uint32_t>& words() const { return words_; }

    bool operator==(const NumberSet&) const = default;

private:
    void shorten() {
        while (!words_.empty() && !words_.back()) words_.pop_back();
    }
    std::vector<uint32_t> words_;  // the last one is never 0
};

}  // namespace rerun::match
