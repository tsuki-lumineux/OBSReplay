#pragma once
#include <memory>
#include <string>

namespace replay {
struct OverlayToastData {
    bool success = true;
    std::wstring title;
    std::wstring detail;
    std::string theme = "original";
    std::string position = "top-right"; // top-right, top-left, bottom-right, bottom-left
    bool animate = true;
};

// Top-most, non-focus-stealing, click-through overlay notification for in-game / desktop replay feedback.
// Must be created, shown, and destroyed on the UI message-loop thread.
class OverlayToast {
public:
    OverlayToast();
    ~OverlayToast();
    OverlayToast(const OverlayToast&) = delete;
    OverlayToast& operator=(const OverlayToast&) = delete;
    void show(const OverlayToastData& data);
    void hide();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
