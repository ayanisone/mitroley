// The inspector's building blocks (DesignSystem.swift Field, SectionTitle, QuietField, QuietEditor, TimeEntry,
// LengthChoice; MoreUI.swift ListRow, Caption; Inspector.swift PanelTitle), stacked in a column the way a SwiftUI
// VStack(spacing: 12) with 16 points of padding lays them out.
// Every row reads its values through functions, so sync() brings a built panel up to date after any change without
// building it again; a panel is only rebuilt when its shape changes (another selection, a row appearing).
#pragma once

#include "UI/Look/Look.h"
#include "UI/Look/Controls.h"
#include "UI/Mixer/Controls.h"
#include <visage/widgets.h>

namespace mt::insp {

using Text = std::function<std::string()>;
using Flag = std::function<bool()>;

class Row : public visage::Frame {
public:
    /// The height the row takes at this width.
    virtual float measure (float width) = 0;
    /// Reads the session again.
    virtual void sync() { redraw(); }
    /// Extra room above the row (a section title's .padding(.top, 6)).
    float above = 0;
};

/// The column of rows.
class Form : public visage::Frame {
public:
    template <typename R, typename... A>
    R* add (A&&... a) {
        auto r = std::make_unique<R> (std::forward<A> (a)...);
        auto* p = r.get();
        addChild (p);
        rows.push_back (std::move (r));
        return p;
    }
    /// Places the rows for this width; returns the height of the whole column.
    float layout (float width);
    void sync();
    static constexpr float pad = 16, spacing = 12;
    /// Called when a row asks for the column to be laid out again (a text box grew).
    std::function<void()> relayout;

private:
    std::vector<std::unique_ptr<Row>> rows;
};

/// PanelTitle: a small capital subtitle over the name.
class TitleRow : public Row {
public:
    TitleRow (Text subtitle, Text title) : sub (std::move (subtitle)), name (std::move (title)) { setIgnoresMouseEvents (true, false); }
    float measure (float w) override;
    void draw (visage::Canvas&) override;
private:
    Text sub, name;
};

/// SectionTitle, optionally with a small control at its right end (the Spaces "+", the Plug-ins "Add").
class SectionRow : public Row {
public:
    explicit SectionRow (std::string t) : text (std::move (t)) { above = 6; }
    float measure (float) override { return 16; }
    void draw (visage::Canvas&) override;
    void resized() override;
    /// A control at the right end, owned by the row.
    void setAccessory (std::unique_ptr<visage::Frame> f, float width, float height);
private:
    std::string text;
    std::unique_ptr<visage::Frame> accessory;
    float aw = 0, ah = 0;
};

/// Caption (11.5, secondary) or any wrapped line of text.
class TextRow : public Row {
public:
    TextRow (Text t, float size = 11.5f, std::function<Colour()> colour = [] { return Theme::secondary(); }, bool semibold = false)
        : text (std::move (t)), size (size), colour (std::move (colour)), semibold (semibold) { setIgnoresMouseEvents (true, false); }
    float measure (float w) override;
    void draw (visage::Canvas&) override;
    /// Hidden when the text is empty.
private:
    Text text;
    float size;
    std::function<Colour()> colour;
    bool semibold;
};

/// A text box in the app's style (QuietField, one line; QuietEditor, several and growing). Each change is written
/// with `set` as it is typed (Store::live); leaving the box or Return ends the edit (`done`, Store::commit).
class EditRow : public Row {
public:
    EditRow (std::string placeholder, Text get, std::function<void (const std::string&)> set, float minHeight = 0);
    ~EditRow() override;
    float measure (float w) override;
    void sync() override;
    void resized() override;
    void draw (visage::Canvas&) override;
    std::function<void()> done;
    /// When set, Return calls this (Shift-Return still makes a new line).
    std::function<void()> submit;
    std::string current() const;
    void clear();
    /// The text sits at the right, as a number in a box does (TimeEntry).
    void alignRight();

    class Box;
private:
    std::unique_ptr<Box> box;
    Text get;
    std::function<void (const std::string&)> set;
    float minHeight;
    bool multi;
    std::string shown;
};

/// Field: a label and a live value over a control (a slider, or a slider and a box to type a length in).
class FieldRow : public Row {
public:
    FieldRow (std::string title, Text value) : title (std::move (title)), value (std::move (value)) {}
    float measure (float) override { return 14 + 3 + (control ? controlHeight : 0); }
    void sync() override;
    void resized() override;
    void draw (visage::Canvas&) override;

    /// A Slide under the label: `get` reads the value, `set` writes it mid-gesture, `end` when let go.
    Slide* slider (double lo, double hi, bool log, std::function<double()> get, std::function<void (double)> set,
                   std::function<void()> end, std::optional<double> reset, std::function<Colour()> tint);
    /// A box beside the slider to type a length in (TimeEntry).
    void timeEntry (std::function<std::optional<double>()> get, std::function<void (std::optional<double>)> set, Range range, float width);

private:
    std::string title;
    Text value;
    std::unique_ptr<visage::Frame> control;
    std::unique_ptr<EditRow> entry;
    std::function<double()> get;
    std::function<std::optional<double>()> entryGet;
    float controlHeight = Slide::kHeight, entryWidth = 0;
};

/// A row of pill buttons (PillButtonStyle), left to right, at their own widths.
class ButtonsRow : public Row {
public:
    PillButton* add (Text label, std::function<void()> click, bool prominent = false, Flag enabled = {});
    float measure (float) override { return PillButton::kHeight; }
    void sync() override;
    void resized() override;
private:
    struct B { std::unique_ptr<PillButton> b; Text label; Flag enabled; };
    std::vector<B> buttons;
};

/// A Menu label: the current choice on a raised plate with up-down chevrons; a click opens the menu `build` makes.
class MenuRow : public Row {
public:
    MenuRow (Text label, std::function<mixer::Menu()> build, Flag enabled = {});
    float measure (float) override { return 30; }
    void draw (visage::Canvas&) override;
    void mouseDown (const visage::MouseEvent&) override;
    void mouseEnter (const visage::MouseEvent&) override { hover = true; redraw(); }
    void mouseExit (const visage::MouseEvent&) override { hover = false; redraw(); }
    /// A small dot before the label (a space's colour).
    std::function<std::optional<Colour>()> dot;
private:
    Text label;
    std::function<mixer::Menu()> build;
    Flag enabled;
    bool hover = false;
};

/// A switch with its label to the right (Toggle(...).toggleStyle(.switch).controlSize(.small)).
class ToggleRow : public Row {
public:
    ToggleRow (std::string label, Flag on, std::function<void (bool)> set) : label (std::move (label)), on (std::move (on)), set (std::move (set)) {}
    float measure (float) override { return 20; }
    void draw (visage::Canvas&) override;
    void mouseDown (const visage::MouseEvent&) override;
private:
    std::string label;
    Flag on;
    std::function<void (bool)> set;
};

/// A segmented pill, centred (or at the left when `leading`).
class SegmentRow : public Row {
public:
    SegmentRow (std::vector<std::string> labels, float segmentWidth, std::function<int()> get, std::function<void (int)> set, bool leading = false);
    float measure (float) override { return pill.idealHeight(); }
    void sync() override;
    void resized() override;
    SegmentedPill pill;
private:
    std::function<int()> get;
    bool leading;
};

/// ListRow: a lead mark, a title, a detail and a chevron on a raised plate; the whole row is a button.
class ListRow : public Pressable {
public:
    ListRow (Text title, Text detail, std::function<void (visage::Canvas&, float cx, float cy)> lead, std::function<void()> click);
    void draw (visage::Canvas&) override;
private:
    std::function<void (visage::Canvas&, float w, float h)> paintFn;
};
class ListItemRow : public Row {
public:
    template <typename... A> explicit ListItemRow (A&&... a) : row (std::forward<A> (a)...) { addChild (&row); }
    float measure (float) override { return 32; }
    void resized() override { row.setBounds (localBounds()); }
    void sync() override { row.redraw(); }
    ListRow row;
};

/// A plain text button (.buttonStyle(.plain) in the accent, or "‹ Session" in secondary).
class LinkRow : public Row {
public:
    LinkRow (Text t, std::function<void()> click, std::function<Colour()> colour = [] { return Theme::accent(); }, bool back = false, float size = 12)
        : text (std::move (t)), click (std::move (click)), colour (std::move (colour)), back (back), size (size) {}
    float measure (float) override { return 18; }
    void draw (visage::Canvas&) override;
    void mouseDown (const visage::MouseEvent&) override { held = true; redraw(); }
    void mouseUp (const visage::MouseEvent& e) override;
private:
    Text text;
    std::function<void()> click;
    std::function<Colour()> colour;
    bool back, held = false;
    float size;
};

/// A raised plate holding frames laid out by `place` (a take, a plug-in).
class PlateRow : public Row {
public:
    PlateRow (float height, std::function<void (visage::Canvas&, PlateRow&)> paint) : h (height), paint (std::move (paint)) {}
    float measure (float) override { return h; }
    void draw (visage::Canvas& c) override { paint (c, *this); }
    void resized() override { if (place) place (*this); }
    void mouseDown (const visage::MouseEvent& e) override { if (click) click (e); }
    std::function<void (PlateRow&)> place;
    std::function<void (const visage::MouseEvent&)> click;
    template <typename F> F* own (std::unique_ptr<F> f) { auto* p = f.get(); addChild (p); owned.push_back (std::move (f)); return p; }
private:
    float h;
    std::function<void (visage::Canvas&, PlateRow&)> paint;
    std::vector<std::unique_ptr<visage::Frame>> owned;
};

/// A few small helpers the panels share.
std::string percent (double v);
std::string signedDb (double v);
/// TimeEntry.parse / .show: "12.5" or "1:05".
std::optional<double> parseTime (const std::string&);
std::string showTime (double);
/// The chevron.right of a list row, centred on (cx, cy).
void chevronRight (visage::Canvas&, float cx, float cy, visage::Color, float size = 9);
/// A raised rounded plate (Theme.raised, 8 pt corners).
void plate (visage::Canvas&, float x, float y, float w, float h, Colour fill, float radius = 8);

} // namespace mt::insp
