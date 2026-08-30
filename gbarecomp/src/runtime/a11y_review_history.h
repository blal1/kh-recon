// a11y_review_history.h — bounded keyboard-review history for spoken game text.
#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <string>

namespace gbarecomp {

struct A11yReviewEntry {
    std::uint64_t frame = 0;
    std::string source;
    std::string text;
};

class A11yReviewHistory {
public:
    explicit A11yReviewHistory(std::size_t capacity = 64);

    void clear();
    void record(std::uint64_t frame, const char* source, const std::string& text);

    bool latest(std::string* spoken) const;
    bool previous(std::string* spoken);
    bool next(std::string* spoken);

    std::size_t size() const { return entries_.size(); }
    std::size_t capacity() const { return capacity_; }

    static const char* help_text();

private:
    std::string format(std::size_t index) const;

    std::size_t capacity_ = 64;
    std::deque<A11yReviewEntry> entries_;
    // entries_.size() means the live position after the newest entry.
    std::size_t cursor_ = 0;
};

}  // namespace gbarecomp
