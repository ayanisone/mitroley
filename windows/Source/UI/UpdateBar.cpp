#include "UI/UpdateBar.h"
#include "UI/Platform.h"
#include "UI/Look/Look.h"
#include "UI/Look/Glass.h"
#ifdef _WIN32
#include <windows.h>
#endif

namespace mt {

UpdateBar::UpdateBar (Store& s) : store (s) {
    setOnTop (true);
    setVisible (false);
    addChild (&primary);
    addChild (&secondary);
    primary.onClick = [this] {
        Update::note ("pressed " + std::string (state == State::offer ? "Update" : state == State::ready ? "Restart Now" : "Open Page"));
        if (state == State::offer && found) {
            enter (State::downloading);
            workerDone = false;
            if (worker.joinable()) worker.join();
            worker = std::thread ([this, rel = *found] {
                auto st = Update::download (rel);
                { std::lock_guard g (lock); staged = std::move (st); }
                workerDone = true;
            });
        } else if (state == State::ready) {
            std::string error;
            store.save();
            if (Update::startSwap (staged.folder, error)) {
                enter (State::done);
#ifdef _WIN32
                PostQuitMessage (0);
#endif
            } else {
                staged.error = error;
                enter (State::failed);
            }
        } else if (state == State::failed && found && ! found->page.empty()) {
            Platform::openPath (pathFrom (found->page));
        }
    };
    secondary.onClick = [this] {
        Update::note ("pressed Not Now / Later / Close");
        if (found) { store.settings().set ("updateSkipped", found->version); store.settings().save(); }
        enter (State::done);
    };
    startTimer (500);
}

UpdateBar::~UpdateBar() {
    stopTimer();
    if (worker.joinable()) worker.detach();   // a download in flight must not hold up quitting
}

void UpdateBar::enter (State s) {
    state = s;
    switch (s) {
        case State::offer:       primary.setText ("Update"); secondary.setText ("Not Now"); break;
        case State::ready:       primary.setText ("Restart Now"); secondary.setText ("Later"); break;
        case State::failed:      primary.setText ("Open Page"); secondary.setText ("Close"); break;
        default: break;
    }
    const bool buttons = s == State::offer || s == State::ready || s == State::failed;
    primary.setVisible (buttons);
    secondary.setVisible (buttons);
    setVisible (s == State::offer || s == State::downloading || s == State::ready || s == State::failed);
    layoutButtons();
    redraw();
}

void UpdateBar::layoutButtons() {
    const float bw = secondary.idealWidth(), pw = primary.idealWidth(), y = (kHeight - PillButton::kHeight) / 2;
    secondary.setBounds (kWidth - 14 - bw, y, bw, PillButton::kHeight);
    primary.setBounds (kWidth - 14 - bw - 8 - pw, y, pw, PillButton::kHeight);
}

void UpdateBar::timerCallback() {
    if (since < 0) since = nowSeconds();
    if (state == State::idle && nowSeconds() - since > 4 && ! (blocked && blocked())) {
        if (! store.settings().flag ("checkUpdates", true)) { enter (State::done); stopTimer(); return; }
        state = State::checking;
        worker = std::thread ([this] {
            auto r = Update::check();
            { std::lock_guard g (lock); found = r; }
            workerDone = true;
        });
    } else if (state == State::checking && workerDone) {
        worker.join();
        workerDone = false;
        std::lock_guard g (lock);
        if (found && store.settings().string ("updateSkipped") != found->version) enter (State::offer);
        else { enter (State::done); stopTimer(); }
    } else if (state == State::downloading && workerDone) {
        worker.join();
        workerDone = false;
        std::lock_guard g (lock);
        Update::note (staged.error.empty() ? "downloaded and checked " + (found ? found->version : std::string()) : "download failed: " + staged.error);
        enter (staged.error.empty() ? State::ready : State::failed);
    } else if (state == State::downloading) {
        redraw();   // the moving dots
    }
}

void UpdateBar::draw (visage::Canvas& c) {
    const float w = width(), h = height();
    GlassPanel::drawShadow (c, 0, 0, w, h, 14);
    c.setColor (vc (Theme::current().panel.mix (Colour::hex (0xffffff), 0.06)));
    c.roundedRectangle (0, 0, w, h, 14);
    c.setColor (visage::Brush::vertical (white (0.22f), white (0.08f)));
    c.roundedRectangleBorder (0, 0, w, h, 14, 1);
    c.setColor (vc (Theme::accent()));
    c.circle (18, h / 2 - 7, 14);
    const std::string v = found ? found->version : "";
    std::string title, line;
    switch (state) {
        case State::offer:
            title = "momolay " + v + " is available";
            line = "You have " + Update::version() + ". Updating keeps your sessions and settings.";
            break;
        case State::downloading: {
            const int dots = 1 + (int) std::fmod (nowSeconds() * 2, 3.0);
            title = "Downloading momolay " + v + std::string (dots, '.');
            line = "You can keep working. It is checked before it is used.";
            break;
        }
        case State::ready:
            title = "momolay " + v + " is ready";
            line = "Restart Now saves your session, updates and opens it again.";
            break;
        case State::failed:
            title = "The update didn't work";
            line = staged.error;
            break;
        default: return;
    }
    const float tw = w - 44 - (primary.isVisible() ? primary.width() + secondary.width() + 36 : 14);
    drawText (c, title, 12, true, white (1), 44, 8, tw, 17);
    drawText (c, line, 11.5f, false, vc (Theme::secondary()), 44, 25, tw, 16);
}

} // namespace mt
