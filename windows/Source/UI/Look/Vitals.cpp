#include "Vitals.h"
#include "Store.h"
#include <filesystem>
#include <thread>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#pragma comment(lib, "psapi.lib")
#endif

namespace mt {

std::atomic<int> VitalsBox::frames { 0 };

namespace {
constexpr float rowH = 15, rowGap = 3, padY = 8, padX = 10;
std::string sizeText (uint64_t b) {
    return b >= 1073741824ull ? fmt ("%.2f GB", (double) b / 1073741824.0) : fmt ("%.0f MB", (double) b / 1048576.0);
}
#ifdef _WIN32
uint64_t ticksOf (const FILETIME& f) { return ((uint64_t) f.dwHighDateTime << 32) | f.dwLowDateTime; }
#endif
}

VitalsBox::VitalsBox (Store& s) : store (s) {
    Hints::attach (*this, "What momolay is using right now. Drag it to another corner. The cross hides it; Settings brings it back.");
    setVisible (false);
}

VitalsBox::~VitalsBox() { stopTimer(); }

int VitalsBox::rows() const { return 3 + (system >= 0 ? 1 : 0) + (load >= 0 ? 1 : 0) + (disk->load() >= 0 ? 1 : 0); }

float VitalsBox::idealHeight() const { return padY * 2 + rowH * (float) rows() + rowGap * (float) (rows() - 1); }

void VitalsBox::sync() {
    const bool on = store.settings().flag ("vitalsOn", false);
    if (on && ! running) {
        running = true;
        lastFrames = frames.load();
        lastProc = lastWall = lastIdle = lastKernel = lastUser = 0;
        ticks = 0;
        read();
        startTimer (1000);
    } else if (! on && running) {
        running = false;
        stopTimer();
    }
    setVisible (on);
}

void VitalsBox::place (visage::Bounds a, float transportClear) {
    area = a;
    clear = transportClear;
    if (dragging) return;
    const int corner = (int) store.settings().number ("vitalsCorner", 1);
    const float h = idealHeight();
    // Clear of what already lives in each corner: the tools down the left, the picture's own button at the top right,
    // the transport along the bottom.
    const float x = corner % 2 == 0 ? a.x() + 68 : a.right() - 18 - boxW;
    const float y = corner < 2 ? a.y() + (corner == 1 ? 50 : 18) : a.bottom() - clear - 4 - h;
    setBounds (std::round (x), std::round (y), boxW, h);
}

void VitalsBox::timerCallback() {
    read();
    // Rows can come and go (the audio load once the device rests): keep the card's height in step.
    if (std::abs (height() - idealHeight()) > 0.5f) place (area, clear);
    redraw();
}

void VitalsBox::read() {
#ifdef _WIN32
    FILETIME created, exited, kernel, user, now;
    GetSystemTimeAsFileTime (&now);
    const uint64_t wall = ticksOf (now);
    if (GetProcessTimes (GetCurrentProcess(), &created, &exited, &kernel, &user)) {
        const uint64_t proc = ticksOf (kernel) + ticksOf (user);
        // Per cent of one core, summed over the app's threads (as the Mac counts it).
        if (lastWall && wall > lastWall) cpu = 100.0 * (double) (proc - lastProc) / (double) (wall - lastWall);
        lastProc = proc;
        lastWall = wall;
    }
    FILETIME idleT, kernelT, userT;
    if (GetSystemTimes (&idleT, &kernelT, &userT)) {
        const uint64_t i = ticksOf (idleT), k = ticksOf (kernelT), u = ticksOf (userT);
        // Kernel time includes idle time.
        if (lastKernel) {
            const uint64_t all = (k - lastKernel) + (u - lastUser), busy = all - (i - lastIdle);
            system = all ? 100.0 * (double) busy / (double) all : 0;
        }
        lastIdle = i; lastKernel = k; lastUser = u;
    }
    PROCESS_MEMORY_COUNTERS_EX m {};
    if (GetProcessMemoryInfo (GetCurrentProcess(), (PROCESS_MEMORY_COUNTERS*) &m, sizeof (m))) memory = m.PrivateUsage;
#endif
    load = store.engine().load();
    const int f = frames.load();
    fps = f - lastFrames;
    lastFrames = f;
    // The session's size on disk changes slowly and takes a walk through its files: now and then, off this thread.
    if (ticks % 20 == 0 && ! store.folder.empty() && ! walking->exchange (true)) {
        auto out = disk;
        auto busy = walking;
        Path folder = store.folder;
        std::thread ([out, busy, folder] {
            int64_t bytes = 0;
            std::error_code ec;
            for (auto it = std::filesystem::recursive_directory_iterator (folder, std::filesystem::directory_options::skip_permission_denied, ec);
                 ! ec && it != std::filesystem::recursive_directory_iterator(); it.increment (ec)) {
                std::error_code e2;
                if (it->is_regular_file (e2)) bytes += (int64_t) it->file_size (e2);
            }
            out->store (bytes);
            busy->store (false);
        }).detach();
    }
    ++ticks;
}

void VitalsBox::draw (visage::Canvas& c) {
    const float W = width(), H = height();
    // Light enough to see the picture through.
    c.setColor (black (0.32f));
    c.roundedRectangle (0, 0, W, H, 9);
    c.setColor (white (0.1f));
    c.roundedRectangleBorder (0, 0, W, H, 9, 0.5f);
    const auto green = Colour::hex (0x4dd980), amber = Colour::hex (0xffb340);
    float y = padY;
    auto row = [&] (const std::string& name, const std::string& value, visage::Color col) {
        drawText (c, name, 10.5f, true, vc (Theme::secondary()), padX, y, W - 2 * padX, rowH, visage::Font::kLeft);
        drawText (c, value, 10.5f, true, col, padX, y, W - 2 * padX, rowH, visage::Font::kRight);
        y += rowH + rowGap;
    };
    auto heat = [&] (double v, double warm, double hot) { return vc (v > hot ? Theme::danger() : v > warm ? amber : green); };
    row ("CPU", fmt ("%.0f%%", cpu), heat (cpu, 40, 80));
    if (system >= 0) row ("System", fmt ("%.0f%%", system), heat (system, 50, 85));
    row ("Memory", sizeText (memory), white (1));
    if (load >= 0) row ("Audio", fmt ("%.0f%%", load * 100), heat (load * 100, 40, 75));
    row ("Backdrop", fmt ("%.0f fps", fps), white (1));
    if (const auto d = disk->load(); d >= 0) row ("Session", sizeText ((uint64_t) d), white (1));
    if (over) {
        // A small close button on the card itself while the pointer is on it.
        const auto b = closeBox();
        c.setColor (black (0.75f));
        c.circle (b.x(), b.y(), b.width());
        c.setColor (white (0.9f));
        const float cx = b.x() + 8, cy = b.y() + 8;
        c.segment (cx - 2.8f, cy - 2.8f, cx + 2.8f, cy + 2.8f, 1.3f, true);
        c.segment (cx - 2.8f, cy + 2.8f, cx + 2.8f, cy - 2.8f, 1.3f, true);
    }
}

void VitalsBox::mouseDown (const visage::MouseEvent& e) {
    if (e.isRightButton() || (over && closeBox().contains (e.position))) {
        store.settings().set ("vitalsOn", false);
        store.settings().save();
        store.changed();
        return;
    }
    dragging = true;
    grab = e.windowPosition();
    startTopLeft = { x(), y() };
}

void VitalsBox::mouseDrag (const visage::MouseEvent& e) {
    if (! dragging) return;
    const auto p = e.windowPosition();
    setTopLeft (startTopLeft.x + (p.x - grab.x), startTopLeft.y + (p.y - grab.y));
}

void VitalsBox::mouseUp (const visage::MouseEvent&) {
    if (! dragging) return;
    dragging = false;
    // Whichever corner of the picture's space it was let go nearest to.
    const bool left = x() + width() / 2 < area.x() + area.width() / 2, top = y() + height() / 2 < area.y() + area.height() / 2;
    store.settings().set ("vitalsCorner", (top ? 0 : 2) + (left ? 0 : 1));
    store.settings().save();
    place (area, clear);
}

} // namespace mt
