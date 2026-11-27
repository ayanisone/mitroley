#include "Form.h"
#include <cmath>

namespace mt::insp {

// MARK: - Helpers

std::string percent (double v) { return fmt ("%.0f%%", v * 100); }
std::string signedDb (double v) { return fmt ("%+.1f dB", v); }

std::optional<double> parseTime (const std::string& raw) {
    std::string t;
    for (char ch : raw) if (ch != 's' && ch != 'S' && ch != ' ') t += ch == ',' ? '.' : ch;
    if (t.empty()) return {};
    try {
        auto colon = t.find (':');
        if (colon != std::string::npos) {
            size_t a = 0, b = 0;
            double m = std::stod (t.substr (0, colon), &a), s = std::stod (t.substr (colon + 1), &b);
            if (a != colon || b != t.size() - colon - 1) return {};
            return m * 60 + s;
        }
        size_t n = 0;
        double v = std::stod (t, &n);
        if (n != t.size()) return {};
        return v;
    } catch (...) { return {}; }
}

std::string showTime (double v) {
    if (v < 60) return v == std::round (v) ? fmt ("%.0f", v) : fmt ("%.1f", v);
    auto s = fmt ("%d:%04.1f", (int) v / 60, std::fmod (v, 60.0));
    if (auto p = s.find (".0"); p != std::string::npos) s.erase (p, 2);
    return s;
}

void chevronRight (visage::Canvas& c, float cx, float cy, visage::Color colour, float size) {
    c.setColor (colour);
    float h = size / 2, w = size / 4;
    c.segment (cx - w, cy - h, cx + w, cy, 1.6f, true);
    c.segment (cx + w, cy, cx - w, cy + h, 1.6f, true);
}

void plate (visage::Canvas& c, float x, float y, float w, float h, Colour fill, float radius) {
    c.setColor (vc (fill));
    c.roundedRectangle (x, y, w, h, radius);
}

// MARK: - Form

float Form::layout (float width) {
    float y = pad, inner = std::max (40.0f, width - 2 * pad);
    bool first = true;
    for (auto& r : rows) {
        float h = r->measure (inner);
        if (h <= 0) { r->setVisible (false); continue; }
        r->setVisible (true);
        if (! first) y += spacing;
        y += r->above;
        r->setBounds (pad, y, inner, h);
        y += h;
        first = false;
    }
    return y + pad;
}

void Form::sync() { for (auto& r : rows) r->sync(); }

// MARK: - Title and text

float TitleRow::measure (float w) {
    auto lines = std::min<size_t> (2, std::max<size_t> (1, wrapText (name(), 19, w, true).size()));
    return 14 + 2 + 24 * (float) lines + 2;
}

void TitleRow::draw (visage::Canvas& c) {
    drawTracked (c, upper (sub()), 10, 0.8f, vc (Theme::tertiary()), 0, 0, width(), 14);
    auto lines = wrapText (name(), 19, width(), true);
    for (size_t i = 0; i < std::min<size_t> (2, lines.size()); ++i)
        drawText (c, lines[i], 19, true, vc (Theme::primary()), 0, 16 + 24 * (float) i, width(), 24);
}

void SectionRow::draw (visage::Canvas& c) {
    drawTracked (c, upper (text), 10, 0.8f, vc (Theme::tertiary()), 0, 0, width(), height());
}

void SectionRow::setAccessory (std::unique_ptr<visage::Frame> f, float w, float h) {
    accessory = std::move (f);
    aw = w; ah = h;
    addChild (accessory.get());
    resized();
}

void SectionRow::resized() {
    if (accessory) accessory->setBounds (width() - aw, (height() - ah) / 2, aw, ah);
}

float TextRow::measure (float w) {
    auto t = text();
    if (t.empty()) return 0;
    return (float) wrapText (t, size, w, semibold).size() * std::ceil (size * 1.32f);
}

void TextRow::draw (visage::Canvas& c) {
    float lh = std::ceil (size * 1.32f), y = 0;
    for (auto& l : wrapText (text(), size, width(), semibold)) {
        drawText (c, l, size, semibold, vc (colour()), 0, y, width(), lh);
        y += lh;
    }
}

// MARK: - Text boxes

class EditRow::Box : public visage::TextEditor {
public:
    std::function<void (bool)> focus;
    void focusChanged (bool is, bool clicked) override {
        visage::TextEditor::focusChanged (is, clicked);
        if (focus) focus (is);
    }
};

EditRow::EditRow (std::string placeholder, Text g, std::function<void (const std::string&)> s, float minH)
    : box (std::make_unique<Box>()), get (std::move (g)), set (std::move (s)), minHeight (minH), multi (minH > 0) {
    box->setFont (uiFont (13));
    box->setDefaultText (placeholder);
    box->setMargin (9, multi ? 8.0f : 0.0f);
    box->setBackgroundRounding (7);
    if (multi) { box->setMultiLine (true); box->setLineBreaks(); box->setJustification (visage::Font::kTopLeft); }
    else box->setTextFieldEntry();
    box->setSelectOnFocus (false);
    shown = get();
    box->setText (shown);
    box->onTextChange() = [this] {
        shown = box->text().toUtf8();
        if (set) set (shown);
        if (multi) if (auto* f = dynamic_cast<Form*> (parent())) if (f->relayout) f->relayout();
    };
    box->onEnterKey() = [this] {
        if (submit) { submit(); return; }
        if (done) done();
    };
    box->onEscapeKey() = [this] { if (done) done(); };
    box->focus = [this] (bool on) { if (! on && done) done(); };
    addChild (box.get());
}

EditRow::~EditRow() = default;

std::string EditRow::current() const { return box->text().toUtf8(); }
void EditRow::alignRight() { box->setJustification (visage::Font::kRight); }
void EditRow::clear() { shown.clear(); box->setText (""); }

float EditRow::measure (float w) {
    if (! multi) return 28;
    auto t = shown.empty() ? std::string ("x") : shown;
    float lines = 0;
    std::string para;
    for (size_t i = 0; i <= t.size(); ++i) {
        if (i == t.size() || t[i] == '\n') { lines += (float) std::max<size_t> (1, wrapText (para, 13, w - 20).size()); para.clear(); }
        else para += t[i];
    }
    return std::max (minHeight, std::min (10.0f, lines) * 17 + 16);
}

void EditRow::sync() {
    // Never under the caret: what is being typed is the truth until the box is left.
    if (box->hasKeyboardFocus()) return;
    auto now = get();
    if (now != shown) { shown = now; box->setText (now); }
}

void EditRow::resized() { box->setBounds (localBounds()); }

void EditRow::draw (visage::Canvas& c) { plate (c, 0, 0, width(), height(), Theme::raised(), 7); }

// MARK: - Field

Slide* FieldRow::slider (double lo, double hi, bool log, std::function<double()> g, std::function<void (double)> s,
                         std::function<void()> end, std::optional<double> reset, std::function<Colour()> tint) {
    auto sl = std::make_unique<Slide> (lo, hi, log);
    auto* p = sl.get();
    get = std::move (g);
    p->setValue (get());
    p->setReset (reset);
    if (tint) p->setTint (tint());
    p->onChange = std::move (s);
    p->onEnd = std::move (end);
    control = std::move (sl);
    addChild (control.get());
    return p;
}

void FieldRow::timeEntry (std::function<std::optional<double>()> g, std::function<void (std::optional<double>)> s, Range r, float w) {
    entryGet = g;
    entryWidth = w;
    auto text = [g] { auto v = g(); return v ? showTime (*v) : std::string(); };
    entry = std::make_unique<EditRow> ("", text, nullptr);
    auto* e = entry.get();
    e->alignRight();
    e->done = [this, e, s, g, r] {
        auto typed = e->current();
        if (auto v = parseTime (typed)) s (clamp (std::round (*v * 10) / 10, r.lo, r.hi));
        else if (trim (typed).empty()) s (std::nullopt);
        // The box then shows what was taken, so a typo or a number out of range is seen at once.
        visage::runOnEventThread ([e, g] { (void) g; e->sync(); });
    };
    Hints::attach (*e, "Type a length: seconds, such as 12.5, or minutes and seconds, such as 1:05.");
    controlHeight = 26;
    addChild (e);
}

void FieldRow::sync() {
    if (auto* s = dynamic_cast<Slide*> (control.get()); s && get) s->setValue (get());
    if (entry) entry->sync();
    redraw();
}

void FieldRow::resized() {
    float y = 17, gap = entry ? 8.0f : 0.0f, ew = entry ? entryWidth : 0.0f;
    if (control) control->setBounds (0, y + (controlHeight - Slide::kHeight) / 2, width() - ew - gap, Slide::kHeight);
    if (entry) entry->setBounds (width() - ew, y, ew, 26);
}

void FieldRow::draw (visage::Canvas& c) {
    drawText (c, title, 11, true, vc (Theme::secondary()), 0, 0, width(), 14);
    drawText (c, value ? value() : std::string(), 11, true, white (0.85f), 0, 0, width(), 14, visage::Font::kRight);
}

// MARK: - Buttons

PillButton* ButtonsRow::add (Text label, std::function<void()> click, bool prominent, Flag enabled) {
    auto b = std::make_unique<PillButton> (label(), prominent);
    auto* p = b.get();
    p->onClick = std::move (click);
    if (enabled) p->setEnabled (enabled());
    addChild (p);
    buttons.push_back ({ std::move (b), std::move (label), std::move (enabled) });
    return p;
}

void ButtonsRow::sync() {
    for (auto& b : buttons) {
        b.b->setText (b.label());
        if (b.enabled) b.b->setEnabled (b.enabled());
    }
    resized();
}

void ButtonsRow::resized() {
    float x = 0;
    for (auto& b : buttons) {
        float w = std::min (b.b->idealWidth(), std::max (40.0f, width() - x));
        b.b->setBounds (x, 0, w, PillButton::kHeight);
        x += w + 8;
    }
}

// MARK: - Menu

MenuRow::MenuRow (Text l, std::function<mixer::Menu()> b, Flag e) : label (std::move (l)), build (std::move (b)), enabled (std::move (e)) {}

void MenuRow::draw (visage::Canvas& c) {
    bool on = ! enabled || enabled();
    plate (c, 0, 0, width(), height(), Theme::raised().mix (Colour::hex (0xffffff), hover && on ? 0.03 : 0.0));
    float x = 10;
    if (dot) if (auto d = dot()) {
        c.setColor (vc (*d));
        c.circle (x, height() / 2 - 4, 8);
        x += 16;
    }
    drawText (c, label(), 12.5f, true, on ? vc (Theme::primary()) : vc (Theme::tertiary()), x, 0, width() - x - 26, height());
    Icons::draw (c, Icon::chevronUpDown, width() - 22, (height() - 12) / 2, 12, 12, vc (Theme::tertiary()), 1.2f);
}

void MenuRow::mouseDown (const visage::MouseEvent&) {
    if (enabled && ! enabled()) return;
    auto m = build();
    if (! m.empty()) m.show (this, { 0, height() + 2 });
}

// MARK: - Toggle

void ToggleRow::draw (visage::Canvas& c) {
    bool lit = on();
    float w = 30, h = 17, y = (height() - h) / 2;
    c.setColor (vc (lit ? Theme::accent() : Colour::rgb (1, 1, 1, 0.14)));
    c.roundedRectangle (0, y, w, h, h / 2);
    float k = h - 4, kx = lit ? w - k - 2 : 2;
    c.setColor (white (1));
    c.circle (kx, y + 2, k);
    drawText (c, label, 12, false, vc (Theme::primary()), w + 10, 0, width() - w - 10, height());
}

void ToggleRow::mouseDown (const visage::MouseEvent&) {
    bool now = ! on();
    auto s = set;
    visage::runOnEventThread ([s, now] { s (now); });
}

// MARK: - Segments

SegmentRow::SegmentRow (std::vector<std::string> labels, float segmentWidth, std::function<int()> g, std::function<void (int)> s, bool lead)
    : pill (std::move (labels), segmentWidth), get (std::move (g)), leading (lead) {
    pill.setSelected (get(), false);
    pill.onSelect = [s] (int i) { visage::runOnEventThread ([s, i] { s (i); }); };
    addChild (&pill);
}

void SegmentRow::sync() { pill.setSelected (get()); }

void SegmentRow::resized() {
    float w = std::min (width(), pill.idealWidth());
    pill.setBounds (leading ? 0 : (width() - w) / 2, 0, w, pill.idealHeight());
}

// MARK: - Links

void LinkRow::draw (visage::Canvas& c) {
    auto ink = vc (colour().opacity (held ? 0.6 : 1));
    float x = 0;
    if (back) {
        c.setColor (ink);
        c.segment (6, height() / 2 - 4.5f, 2, height() / 2, 1.6f, true);
        c.segment (2, height() / 2, 6, height() / 2 + 4.5f, 1.6f, true);
        x = 13;
    }
    drawText (c, text(), size, back, ink, x, 0, width() - x, height());
}

void LinkRow::mouseUp (const visage::MouseEvent& e) {
    held = false;
    redraw();
    if (localBounds().contains (e.position) && click) visage::runOnEventThread (click);
}

// MARK: - List rows

ListRow::ListRow (Text title, Text detail, std::function<void (visage::Canvas&, float, float)> lead, std::function<void()> click) {
    setPressScale (0.98f);
    onClick = [click] { visage::runOnEventThread (click); };
    struct State { Text t, d; std::function<void (visage::Canvas&, float, float)> l; };
    auto st = std::make_shared<State> (State { std::move (title), std::move (detail), std::move (lead) });
    // Kept in the hint slot: the row draws from these.
    paintFn = [st] (visage::Canvas& c, float w, float h) {
        float x = 10;
        if (st->l) { st->l (c, x + 7, h / 2); x += 22; }
        float dw = st->d ? textWidth (st->d(), 11) : 0;
        drawText (c, st->t(), 13, true, vc (Theme::primary()), x, 0, w - x - dw - 30, h);
        if (st->d) drawText (c, st->d(), 11, false, vc (Theme::tertiary()), 0, 0, w - 24, h, visage::Font::kRight);
        chevronRight (c, w - 15, h / 2, vc (Theme::tertiary()));
    };
}

void ListRow::draw (visage::Canvas& c) {
    float k = scale(), w = width() * k, h = height() * k;
    float x = (width() - w) / 2, y = (height() - h) / 2;
    plate (c, x, y, w, h, Theme::raised().mix (Colour::hex (0xffffff), hover ? 0.03 : 0.0));
    if (paintFn) paintFn (c, width(), height());
}

} // namespace mt::insp
