// The sheets (SwiftUI .sheet on the Mac): a panel that drops over the middle of the window, with the window dimmed
// behind it, until it is put away. Settings, Export and Check the Mix are sheets. Each lays itself out as a column of
// rows: a title, section titles, wrapped captions, and controls with or without a label. Tall sheets scroll.
#pragma once
#include "UI/Look/Controls.h"
#include "UI/Look/Scroller.h"
#include "UI/Mixer/Controls.h"
#include <visage/widgets.h>

namespace mt {

class Sheet : public visage::Frame {
public:
    explicit Sheet (Store& s, float width) : store (s), sheetWidth (width) {}
    ~Sheet() override;
    Store& store;
    const float sheetWidth;
    /// Set by the layer: puts the sheet away.
    std::function<void()> dismiss;
    /// False while the sheet is busy and must stay (an export running).
    virtual bool canDismiss() const { return true; }
    /// The layer showed the sheet: a chance to put the caret in a field.
    virtual void opened() {}
    /// Return pressed with no field taking it.
    virtual void confirm() {}

    /// Lays the rows out at the sheet's width and returns the height they need.
    float layoutRows();
    void draw (visage::Canvas&) override;
    void resized() override { layoutRows(); }
    /// The rows changed (shown or hidden, new text): lay out again and tell the layer the height may have changed.
    void relayout();
    std::function<void()> onHeightChange;

protected:
    struct Row {
        enum class Kind { title, section, text, control, labelled } kind;
        std::function<std::string()> text;
        visage::Frame* frame = nullptr;
        float height = 0, width = 0;               // a control's size (width 0: the whole line)
        std::function<bool()> shown;
        std::function<visage::Color()> colour;
        float gap = 0;                              // extra space above
        float y = 0, h = 0;
        bool alignRight = false;
    };
    static constexpr float pad = 22, spacing = 12;
    Row& title (std::string t);
    Row& section (std::string t);
    Row& text (std::function<std::string()> t, std::function<visage::Color()> colour = {});
    Row& text (const std::string& t) { return text ([t] { return t; }); }
    /// A control on a line of its own (width 0 fills the line), or a label on the left with the control on the right.
    Row& control (visage::Frame& f, float height, float width = 0);
    Row& labelled (std::string label, visage::Frame& f, float height, float width);
    std::vector<Row> rows;
};

/// The layer that shows one sheet at a time over the whole window.
class SheetLayer : public visage::Frame {
public:
    explicit SheetLayer (Store&);
    ~SheetLayer() override;
    /// "settings", "export", "cutcheck", "dub", "subtitles". Opening one puts the current one away.
    void open (const std::string& which);
    void close();
    bool isOpen() const { return sheet != nullptr; }
    std::string current() const { return which; }
    /// The window's layer, for menus that open a sheet by name (File > Dub Into Other Languages).
    static inline SheetLayer* shown = nullptr;

    void draw (visage::Canvas&) override;
    void resized() override;
    bool keyPress (const visage::KeyEvent&) override;
    void mouseDown (const visage::MouseEvent&) override {}

private:
    void storeChanged();
    void place();
    Store& store;
    int token = 0;
    std::string which;
    std::unique_ptr<Sheet> sheet;
    ScrollView scroller;
    visage::Frame holder;
    visage::Bounds box;
};

// Small pieces the sheets share.

/// A pill showing the current choice that opens a menu of the others.
class Picker : public PillButton {
public:
    struct Option { std::string value, label; };
    Picker (std::vector<Option> options, std::function<std::string()> get, std::function<void (const std::string&)> set);
    void draw (visage::Canvas&) override;
    void refresh();
    /// A new list to choose from (one that arrives later, as DeepSeek's models do).
    void setOptions (std::vector<Option> o) { options = std::move (o); refresh(); }
private:
    std::vector<Option> options;
    std::function<std::string()> get;
    std::function<void (const std::string&)> set;
};

/// A one-line text field on a raised plate (TextField with .roundedBorder).
class Field : public visage::Frame {
public:
    Field (const std::string& placeholder, bool secret = false);
    visage::TextEditor editor;
    std::string text() const { return editor.text().toUtf8(); }
    void setText (const std::string& t) { editor.setText (t); }
    void setPlaceholder (const std::string& p) { editor.setDefaultText (p); }
    void draw (visage::Canvas&) override;
    void resized() override { editor.setBounds (8, 0, width() - 16, height()); }
};

/// A small turning arc while something works (ProgressView). Ticks only while shown and running.
class Spinner : public visage::Frame {
public:
    Spinner();
    void setRunning (bool);
    void draw (visage::Canvas&) override;
private:
    bool running = false;
    double angle = 0;
    FrameClock clock;
};

namespace Sheets {
    /// The folder chooser. Empty when cancelled.
    std::optional<Path> chooseFolder (const std::string& title, const Path& start);
    /// The system's open dialog for a video.
    std::optional<Path> chooseVideo (const std::string& title);
    /// Opens Explorer with the file selected.
    void reveal (const Path&);
    /// A path for display, with the user's folder written as ~.
    std::string shortPath (const Path&);
}

} // namespace mt
