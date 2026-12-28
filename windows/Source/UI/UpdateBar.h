// The bar that offers a newer momolay from GitHub Releases (Services/Update), at the foot of the picture where the
// crash bar sits. It looks once, a few seconds after launch, on a worker thread. States: an offer (Update / Not Now),
// downloading, ready (Restart Now: saves the session, quits, and the new version starts), or a problem (Open Page).
#pragma once
#include "Store.h"
#include "Services/Update.h"
#include "UI/Look/Controls.h"
#include <atomic>
#include <mutex>
#include <thread>

namespace mt {

class UpdateBar : public visage::Frame, private visage::EventTimer {
public:
    explicit UpdateBar (Store&);
    ~UpdateBar() override;
    void draw (visage::Canvas&) override;
    void mouseDown (const visage::MouseEvent&) override {}
    /// While the crash bar is up, this waits.
    std::function<bool()> blocked;
    static constexpr float kWidth = 560, kHeight = 50;

private:
    enum class State { idle, checking, offer, downloading, ready, failed, done };
    void timerCallback() override;
    void enter (State);
    void layoutButtons();

    Store& store;
    PillButton primary { "Update", true }, secondary { "Not Now" };
    std::thread worker;
    std::mutex lock;
    State state = State::idle;
    std::atomic<bool> workerDone { false };
    std::optional<Update::Release> found;    // set by the worker
    Update::Staged staged;                   // set by the worker
    double since = -1;
};

} // namespace mt
