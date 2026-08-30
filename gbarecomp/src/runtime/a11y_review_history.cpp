#include "a11y_review_history.h"

#include <algorithm>
#include <cstdio>

namespace gbarecomp {

A11yReviewHistory::A11yReviewHistory(std::size_t capacity)
    : capacity_(std::max<std::size_t>(1, capacity)) {}

void A11yReviewHistory::clear() {
    entries_.clear();
    cursor_ = 0;
}

void A11yReviewHistory::record(std::uint64_t frame, const char* source,
                               const std::string& text) {
    if (text.empty()) return;
    const std::string safe_source = source && *source ? source : "unknown";
    if (!entries_.empty() && entries_.back().text == text) {
        entries_.back().frame = frame;
        entries_.back().source = safe_source;
        cursor_ = entries_.size();
        return;
    }
    entries_.push_back({frame, safe_source, text});
    while (entries_.size() > capacity_) entries_.pop_front();
    cursor_ = entries_.size();
}

std::string A11yReviewHistory::format(std::size_t index) const {
    if (index >= entries_.size()) return {};
    char prefix[96];
    std::snprintf(prefix, sizeof(prefix), "History %zu of %zu. ",
                  index + 1, entries_.size());
    return std::string(prefix) + entries_[index].text;
}

bool A11yReviewHistory::latest(std::string* spoken) const {
    if (!spoken || entries_.empty()) return false;
    *spoken = entries_.back().text;
    return true;
}

bool A11yReviewHistory::previous(std::string* spoken) {
    if (!spoken || entries_.empty()) return false;
    if (cursor_ > entries_.size()) cursor_ = entries_.size();
    if (cursor_ == 0) return false;
    --cursor_;
    *spoken = format(cursor_);
    return true;
}

bool A11yReviewHistory::next(std::string* spoken) {
    if (!spoken || entries_.empty() || cursor_ >= entries_.size()) return false;
    if (cursor_ + 1 >= entries_.size()) {
        cursor_ = entries_.size();
        return false;
    }
    ++cursor_;
    *spoken = format(cursor_);
    return true;
}

const char* A11yReviewHistory::help_text() {
    return "Accessibility keys. Shift A toggles speech. Shift R repeats the "
           "last game text. Shift T reads the current screen. Shift S reports "
           "accessibility status. Shift V reads current game values such as "
           "health. Coverage is partial and verified screen by screen. Shift H "
           "repeats this help. Shift Page Up and Shift Page Down review "
           "earlier and later game text.";
}

}  // namespace gbarecomp
