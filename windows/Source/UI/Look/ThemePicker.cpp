#include "ThemePicker.h"

#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>
#endif

namespace mt {

namespace {
constexpr float buttonsH = 28, gap = 8, cardH = 8 + 54 + 6 + 15 + 4 + 28 + 8, minCard = 132;
}

ThemePicker::ThemePicker (Store& s) : store (s) {
    for (visage::Frame* f : std::initializer_list<visage::Frame*> { &change, &remove, &restore, &motion }) addChild (f);
    change.onClick = [this] { choosePicture(); };
    remove.onClick = [this] { Backdrops::set ({}, store.theme); store.changed(); };
    restore.onClick = [this] { Backdrops::restore (store.theme); store.changed(); };
    motion.onSelect = [this] (int i) {
        Look::setMotion ((Look::Motion) i);
        store.changed();
        redraw();
    };
    token = store.listen ([this] { refresh(); });
    refresh();
}

ThemePicker::~ThemePicker() { store.unlisten (token); }

float ThemePicker::idealHeight (float w) const {
    const int n = std::max (1, (int) std::floor ((w + gap) / (minCard + gap)));
    const int rows = ((int) Palette::all().size() + n - 1) / n;
    const float buttonRows = w < 420 ? 2.0f : 1.0f;
    return buttonRows * (buttonsH + 8) - 8 + 12 + rows * cardH + (rows - 1) * gap + 22 + 18 + 30 + 50;
}

void ThemePicker::refresh() {
    const auto& t = store.theme;
    const bool has = Backdrops::picture (t) != nullptr;
    change.setText (has ? "Change This Theme's Picture\xe2\x80\xa6" : "Choose a Picture for This Theme\xe2\x80\xa6");
    remove.setVisible (has);
    restore.setVisible (Backdrops::hasShipped (t) && (! has || Backdrops::isOwn (t)));
    motion.setSelected ((int) Look::chosenMotion(), false);
    if (stamp != Backdrops::stamp()) { stamp = Backdrops::stamp(); thumbs.clear(); }
    resized();
}

void ThemePicker::resized() {
    const float W = width();
    // The buttons run on to a second line when the panel is narrow.
    float x = 0, y = 0;
    for (PillButton* b : { &change, &remove, &restore }) {
        if (! b->isVisible()) continue;
        const float w = std::min (W, b->idealWidth());
        if (x > 0 && x + w > W) { x = 0; y += buttonsH + 8; }
        b->setBounds (x, y, w, buttonsH);
        x += w + 8;
    }
    buttonsBottom = y + buttonsH;
    const int n = std::max (1, (int) std::floor ((W + gap) / (minCard + gap)));
    const float cw = std::floor ((W - gap * (n - 1)) / n);
    cards.clear();
    gridTop = buttonsBottom + 12;
    const auto& all = Palette::all();
    for (size_t i = 0; i < all.size(); ++i) {
        const int col = (int) i % n, row = (int) i / n;
        cards.push_back ({ all[i].id, { col * (cw + gap), gridTop + row * (cardH + gap), cw, cardH } });
    }
    const int rows = ((int) all.size() + n - 1) / n;
    motionTop = gridTop + rows * cardH + (rows - 1) * gap + 22;
    motion.setSegmentWidth (std::min (78.0f, std::floor ((W - 6) / 4)));
    motion.setBounds (0, motionTop + 18, motion.idealWidth(), motion.idealHeight());
    const int tw = (int) std::round ((cw - 16) * dpiScale()), th = (int) std::round (54 * dpiScale());
    if (tw != thumbW || th != thumbH) { thumbW = tw; thumbH = th; thumbs.clear(); }
    redraw();
}

Pictures::Bytes ThemePicker::thumb (const std::string& theme, int w, int h) {
    if (auto it = thumbs.find (theme); it != thumbs.end()) return it->second;
    Pictures::Bytes out;
    if (auto bytes = Backdrops::picture (theme)) {
        auto rgba = Pictures::decode (bytes->data(), bytes->size());
        if (! rgba.empty() && w > 0 && h > 0) {
            // Filling the box, as .aspectRatio(contentMode: .fill) does.
            const double ia = (double) rgba.width / rgba.height, ba = (double) w / h;
            double x0 = 0, y0 = 0, x1 = 1, y1 = 1;
            if (ia > ba) { const double f = ba / ia; x0 = 0.5 - f / 2; x1 = 0.5 + f / 2; }
            else { const double f = ia / ba; y0 = 0.5 - f / 2; y1 = 0.5 + f / 2; }
            out = Pictures::tga (rgba, x0, y0, x1, y1, w, h);
        }
    }
    thumbs[theme] = out;
    return out;
}

void ThemePicker::draw (visage::Canvas& c) {
    for (size_t i = 0; i < cards.size(); ++i) {
        const auto& p = Palette::named (cards[i].id);
        const auto b = cards[i].box;
        const bool on = store.theme == p.id;
        c.setColor (vc (Theme::raised().mix (Colour::hex (0xffffff), (int) i == hovered ? 0.03 : 0.0)));
        c.roundedRectangle (b.x(), b.y(), b.width(), b.height(), 9);
        const float tx = b.x() + 8, ty = b.y() + 8, tw = b.width() - 16, th = 54;
        if (auto t = thumb (p.id, thumbW, thumbH)) {
            c.setColor (0xffffffff);   // an image is tinted by the colour in use
            c.image (t->data(), (int) t->size(), tx, ty, thumbW / dpiScale(), thumbH / dpiScale());
        } else {
            // No picture: the theme's colours side by side.
            std::vector<Colour> stripes { p.bg, p.panel, p.glow[0], p.glow[1], p.glow[2], p.accent };
            const float sw = tw / stripes.size();
            for (size_t k = 0; k < stripes.size(); ++k) {
                c.setColor (vc (stripes[k]));
                c.fill (tx + k * sw, ty, sw + 0.5f, th);
            }
        }
        // Round the picture's corners by laying the card colour over them.
        c.setColor (vc (Theme::raised()));
        c.roundedRectangleBorder (tx - 2, ty - 2, tw + 4, th + 4, 7, 2);
        drawText (c, p.name, 12, true, white (1), tx, ty + th + 6, tw, 15);
        auto lines = wrapText (p.about, 10.5f, tw);
        for (size_t k = 0; k < std::min<size_t> (2, lines.size()); ++k)
            drawText (c, lines[k], 10.5f, false, vc (Theme::secondary()), tx, ty + th + 6 + 15 + 2 + k * 13.0f, tw, 13);
        if (on) {
            c.setColor (vc (p.accent));
            c.roundedRectangleBorder (b.x(), b.y(), b.width(), b.height(), 9, 1.5f);
        }
    }
    drawTracked (c, "BACKDROP MOTION", 10, 0.8f, vc (Theme::tertiary()), 0, motionTop, width(), 14);
    auto about = wrapText (Look::about (Look::chosenMotion()), 11, width());
    for (size_t k = 0; k < about.size(); ++k)
        drawText (c, about[k], 11, false, vc (Theme::secondary()), 0, motionTop + 18 + motion.idealHeight() + 6 + k * 15.0f, width(), 15);
}

int ThemePicker::cardAt (visage::Point p) const {
    for (size_t i = 0; i < cards.size(); ++i) if (cards[i].box.contains (p)) return (int) i;
    return -1;
}

void ThemePicker::mouseDown (const visage::MouseEvent& e) {
    const int i = cardAt (e.position);
    if (i < 0) return;
    const auto& p = Palette::named (cards[(size_t) i].id);
    if (store.theme == p.id) return;
    store.theme = p.id;
    store.changed();
}

void ThemePicker::mouseMove (const visage::MouseEvent& e) {
    const int i = cardAt (e.position);
    if (i == hovered) return;
    hovered = i;
    if (i >= 0) {
        const auto& p = Palette::named (cards[(size_t) i].id);
        Hints::shared().set (p.name + " theme. " + p.about);
    }
    redraw();
}

void ThemePicker::mouseExit (const visage::MouseEvent&) {
    hovered = -1;
    redraw();
}

void ThemePicker::choosePicture() {
#ifdef _WIN32
    wchar_t file[MAX_PATH * 4] = {};
    OPENFILENAMEW o {};
    o.lStructSize = sizeof (o);
    o.hwndOwner = (HWND) Look::nativeWindow();
    o.lpstrFilter = L"Pictures (jpg, png, webp)\0*.jpg;*.jpeg;*.png;*.webp\0";
    o.lpstrFile = file;
    o.nMaxFile = (DWORD) std::size (file);
    std::wstring title = L"Choose a picture to hang behind the window";
    o.lpstrTitle = title.c_str();
    o.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER;
    if (GetOpenFileNameW (&o)) { Backdrops::set (Path (file), store.theme); store.changed(); }
#endif
}

} // namespace mt
