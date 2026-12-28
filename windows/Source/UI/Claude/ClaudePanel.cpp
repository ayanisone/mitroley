#include "ClaudePanel.h"
#include "Services/DeepSeek.h"
#include "Services/Secrets.h"
#include "Commands/InspectorHooks.h"
#include <visage/windowing.h>
#include <visage/widgets.h>

#ifdef _WIN32
#include <windows.h>
#include <commdlg.h>
#pragma comment(lib, "comdlg32.lib")
#endif

namespace mt {

namespace {
constexpr float pad = 16, headerH = 48, tabsH = 34;

std::vector<std::string> wrapLines (const std::string& text, float size, float width, bool semibold = false) {
    std::vector<std::string> out;
    for (auto& para : split (text, '\n')) {
        auto lines = wrapText (para, size, width, semibold);
        if (lines.empty()) out.push_back ("");
        for (auto& l : lines) out.push_back (l);
    }
    return out;
}

std::string capitalised (std::string s) { if (! s.empty()) s[0] = (char) std::toupper ((unsigned char) s[0]); return s; }

const std::vector<std::pair<std::string, std::string>>& models() {
    // ClaudeAgent.swift / Panels.swift: the Mac's model ids.
    static const std::vector<std::pair<std::string, std::string>> list = {
        { "claude-opus-5-5", "Claude Opus 5.5" }, { "claude-fable-5-2", "Claude Fable 5.2" }, { "claude-sonnet-5-5", "Claude Sonnet 5.5" } };
    return list;
}
}

const std::vector<std::string>& ClaudePanel::starters() {
    static const std::vector<std::string> list = {
        "Fit the sound to the picture",
        "Automate the mix in detail, shot by shot",
        "Compose music that follows the film, scene by scene",
        "Make the footsteps match the feet, step by step",
        "Sound only the new shots in this revised cut",
        "Redo the voice-over in the film with fitting voices",
        "Set up scenes and spaces only",
        "Add ambience for every scene",
    };
    return list;
}

std::string ClaudePanel::setupCommand() {
    std::string dir;
#ifdef _WIN32
    wchar_t self[MAX_PATH] {};
    GetModuleFileNameW (nullptr, self, MAX_PATH);
    dir = utf8 (std::filesystem::path (self).parent_path());
#endif
    return "claude mcp add momolay -- \"" + dir + "\\momolay-mcp.exe\"";
}

// MARK: - The conversation

/// Draws the entries (or the intro) and answers clicks on the starters, the buttons and your own messages.
class ClaudePanel::Entries : public visage::Frame {
public:
    Entries (ClaudePanel& p) : panel (p) {}
    struct Hit { float x, y, w, h; std::function<void()> action; std::string hint; };

    float measure (float w) { return layout (nullptr, w); }
    void draw (visage::Canvas& c) override { layout (&c, width()); }

    void mouseDown (const visage::MouseEvent& e) override {
        for (auto& h : hits)
            if (e.position.x >= h.x && e.position.x <= h.x + h.w && e.position.y >= h.y && e.position.y <= h.y + h.h) { if (h.action) h.action(); return; }
    }
    void mouseMove (const visage::MouseEvent& e) override {
        std::string hint;
        int over = -1;
        for (size_t i = 0; i < hits.size(); ++i) {
            auto& h = hits[i];
            if (e.position.x >= h.x && e.position.x <= h.x + h.w && e.position.y >= h.y && e.position.y <= h.y + h.h) { hint = h.hint; over = (int) i; }
        }
        if (over != hovered) { hovered = over; redraw(); }
        if (! hint.empty()) Hints::shared().set (hint); else if (! lastHint.empty()) Hints::shared().clear (lastHint);
        lastHint = hint;
    }
    void mouseExit (const visage::MouseEvent&) override { if (! lastHint.empty()) Hints::shared().clear (lastHint); lastHint.clear(); hovered = -1; redraw(); }

    bool copied = false;

private:
    /// Lays out (and with a canvas, draws) everything; returns the height.
    float layout (visage::Canvas* c, float W) {
        auto& agent = panel.agents.active();
        auto list = agent.entries();
        const bool running = agent.running();
        float y = 0;
        const float w = W - 2 * pad;
        std::vector<Hit> next;
        auto text = [&] (const std::string& s, float size, visage::Color col, float x, float width, bool semibold = false, float leading = 1.4f) {
            for (auto& l : wrapLines (s, size, width, semibold)) {
                if (c) drawText (*c, l, size, semibold, col, x, y, width, size * leading);
                y += size * leading;
            }
        };
        auto button = [&] (const std::string& label, bool prominent, std::function<void()> action, const std::string& hint = {}) {
            const float bw = textWidth (label, 12, true) + 28;
            if (c) {
                bool over = hovered == (int) next.size();
                auto fill = prominent ? vc (Theme::accent()) : vc (Theme::raised().mix (Colour::hex (0xffffff), over ? 0.03 : 0.0));
                c->setColor (fill);
                c->roundedRectangle (pad, y, bw, 28, 14);
                drawText (*c, label, 12, true, prominent ? black (0.85f) : white (1), pad, y, bw, 28, visage::Font::kCenter);
            }
            next.push_back ({ pad, y, bw, 28, std::move (action), hint });
            y += 28;
        };
        y += 2;
        if (list.empty()) {
            const bool deep = panel.deepseekChosen();
            text (deep ? "DeepSeek reads the session and the storyboard and fits the sound: scenes, spaces, levels, fades, positions. It cannot see the picture, so give it a storyboard or shot list."
                       : "Claude watches the video, reads the storyboard and fits the sound: scenes, spaces, levels, fades, positions.", 13, vc (Theme::secondary()), pad, w);
            y += 10;
            if (Secrets::has (deep ? Secrets::Key::deepseek : Secrets::Key::anthropic)) {
                const bool video = panel.store.project.video.has_value();
                for (auto& s : starters()) {
                    if (c) {
                        bool over = hovered == (int) next.size();
                        c->setColor (vc (Theme::raised().mix (Colour::hex (0xffffff), over && video ? 0.04 : 0.0)));
                        c->roundedRectangle (pad, y, w, 38, 10);
                        drawText (*c, s, 13, false, video ? white (1) : white (0.4f), pad + 12, y, w - 40, 38);
                        drawText (*c, "\xe2\x86\x97", 11, true, vc (Theme::tertiary()), pad + w - 24, y, 14, 38);
                    }
                    next.push_back ({ pad, y, w, 38, video ? std::function<void()> ([this, s] { panel.send (s); }) : nullptr, {} });
                    y += 38 + 10;
                }
                if (! video) { text ("Add a video first.", 12, vc (Theme::tertiary()), pad, w); y += 10; }
            } else {
                button (deep ? "Add a DeepSeek API Key\xe2\x80\xa6" : "Add an Anthropic API Key\xe2\x80\xa6", true, [this] { panel.store.showSettings = true; panel.store.changed(); });
                y += 14;
            }
            y += 8;
            if (c) drawTracked (*c, "OR DRIVE IT FROM CLAUDE CODE", 10.5f, 0.6f, vc (Theme::tertiary()), pad, y, w, 16);
            y += 22;
            text ("momolay is also an MCP server. Add it once, then ask Claude Code to work on the open session. It can use your other tools too.", 12,
                  vc (Theme::secondary()), pad, w);
            y += 10;
            button (copied ? "Copied" : "Copy Setup Command", false, [this] {
                visage::setClipboardText (setupCommand());
                copied = true;
                redraw();
                auto alive = panel.alive;
                std::thread ([this, alive] {
                    std::this_thread::sleep_for (std::chrono::milliseconds (1600));
                    visage::runOnEventThread ([this, alive] { if (*alive) { copied = false; redraw(); } });
                }).detach();
            }, "Copies the command that registers momolay with Claude Code");
            y += 12;
        }
        for (auto& e : list) {
            switch (e.kind) {
                case AgentEntry::Kind::user: {
                    const float maxW = w * 0.85f;
                    auto lines = wrapLines (e.text, 13, maxW - 22);
                    float tw = 0;
                    for (auto& l : lines) tw = std::max (tw, textWidth (l, 13));
                    std::string attached;
                    for (auto& f : e.files) attached += (attached.empty() ? "" : ", ") + utf8 (f.filename());
                    const float bw = std::min (maxW, std::max (tw, attached.empty() ? 0.0f : std::min (maxW - 22, textWidth (attached, 11))) + 22);
                    const float bh = (float) lines.size() * 18 + 16 + (attached.empty() ? 0 : 16);
                    const float bx = pad + w - bw;
                    const bool canEdit = ! running && e.mark.has_value();
                    if (c) {
                        bool over = hovered == (int) next.size();
                        c->setColor (vc (Theme::accent().opacity (over && canEdit ? 0.28 : 0.2)));
                        c->roundedRectangle (bx, y, bw, bh, 12);
                        float ly = y + 8;
                        for (auto& l : lines) { drawText (*c, l, 13, false, white (1), bx + 11, ly, bw - 22, 18, visage::Font::kRight); ly += 18; }
                        if (! attached.empty()) drawText (*c, attached, 11, false, vc (Theme::secondary()), bx + 11, ly, bw - 22, 16, visage::Font::kRight);
                    }
                    auto id = e.id;
                    auto t = e.text;
                    auto fl = e.files;
                    next.push_back ({ bx, y, bw, bh, canEdit ? std::function<void()> ([this, id, t, fl] { panel.beginEdit (id, t, fl); }) : nullptr,
                                      canEdit ? "Click to change this message and ask again from here" : "" });
                    y += bh;
                    break;
                }
                case AgentEntry::Kind::claude:
                    text (e.text, 13, white (1), pad, w, false, 1.45f);
                    break;
                case AgentEntry::Kind::action: {
                    auto lines = wrapLines (e.text, 12, w - 16);
                    if (lines.size() > 2) lines.resize (2);
                    if (c) drawText (*c, "\xe2\x9c\x93", 10, true, vc (Theme::accent()), pad, y, 12, 17);
                    for (auto& l : lines) { if (c) drawText (*c, l, 12, false, vc (Theme::secondary()), pad + 16, y, w - 16, 17); y += 17; }
                    break;
                }
                case AgentEntry::Kind::error: {
                    if (c) drawText (*c, "!", 11, true, vc (Theme::danger()), pad + 3, y, 12, 17);
                    for (auto& l : wrapLines (e.text, 12, w - 16)) { if (c) drawText (*c, l, 12, false, vc (Theme::danger()), pad + 16, y, w - 16, 17); y += 17; }
                    break;
                }
            }
            y += 10;
        }
        if (running) {
            if (c) {
                // Three dots that brighten in turn, for as long as Claude works.
                const double t = nowSeconds();
                for (int i = 0; i < 3; ++i) {
                    float a = 0.35f + 0.65f * (float) (0.5 + 0.5 * std::sin (t * 5 - i * 0.9));
                    c->setColor (white (a * 0.8f));
                    c->circle (pad + i * 9.0f, y + 6, 5);
                }
                drawText (*c, "Working", 12, false, vc (Theme::secondary()), pad + 34, y, 100, 17);
            }
            y += 24;
        }
        y += 12;
        if (c) hits = std::move (next);
        return y;
    }

    ClaudePanel& panel;
    std::vector<Hit> hits;
    int hovered = -1;
    std::string lastHint;
};

// MARK: - Tabs and the box

class ClaudePanel::Tab : public Pressable {
public:
    std::string name;
    bool on = false, running = false;
    float idealWidth() const { return textWidth (name, 11.5f, on) + 20 + (running ? 12 : 0); }
    void draw (visage::Canvas& c) override {
        const float k = scale(), w = width() * k, h = height() * k, x = (width() - w) / 2, y = (height() - h) / 2;
        c.setColor (white (on ? 0.14f : 0.05f));
        c.roundedRectangle (x, y, w, h, h / 2);
        float tx = x + 10;
        if (running) {
            c.setColor (vc (Theme::accent()));
            c.circle (tx, y + h / 2 - 3, 6);
            tx += 12;
        }
        drawText (c, name, 11.5f, on, on ? white (1) : vc (Theme::secondary()), tx, y, w - (tx - x) - 8, h);
    }
};

/// The box you type in: Return sends, Shift+Return starts a new line.
class ClaudePanel::Editor : public visage::TextEditor {
public:
    std::function<void()> onSend;
    std::function<bool()> onEscape;
    bool keyPress (const visage::KeyEvent& k) override {
        if (k.keyCode() == visage::KeyCode::Return && ! k.isShiftDown()) { if (onSend) onSend(); return true; }
        if (k.keyCode() == visage::KeyCode::Escape && onEscape && onEscape()) return true;
        return visage::TextEditor::keyPress (k);
    }
};

/// The microphone button (Panels.swift): a disc that turns red while listening.
class ClaudePanel::Mic : public Pressable {
public:
    bool listening = false;
    void draw (visage::Canvas& c) override {
        const float k = scale(), d = std::min (width(), height()) * k, x = (width() - d) / 2, y = (height() - d) / 2;
        c.setColor (listening ? vc (Theme::danger()) : white (hover ? 0.11f : 0.07f));
        c.circle (x, y, d);
        const auto ink = listening ? white (1) : vc (Theme::secondary());
        c.setColor (ink);
        const float cx = x + d / 2, cy = y + d / 2;
        // A capsule on a stand.
        c.roundedRectangle (cx - 3, cy - 7, 6, 10, 3);
        c.arc (cx - 6, cy - 6.5f, 12, 1.4f, 3.14159f, 3.14159f, true);
        c.segment (cx, cy + 5.5f, cx, cy + 8, 1.4f, true);
    }
};

// MARK: - The panel

ClaudePanel::ClaudePanel (Store& s, Agents& a) : store (s), agents (a) {
    entries = std::make_unique<Entries> (*this);
    editor = std::make_unique<Editor>();
    scroll.setContent (entries.get());
    addChild (&scroll);
    editor->setMultiLine (true);
    editor->setJustification (visage::Font::kTopLeft);
    editor->setFont (uiFont (13));
    editor->setBackgroundRounding (10);
    editor->setMargin (10, 8);
    editor->setDefaultText (visage::String ("Tell Claude what to do with the sound"));
    editor->onSend = [this] {
        auto t = editor->text().toUtf8();
        if (! agents.active().running() && ! trim (t).empty()) send (t);
    };
    editor->onEscape = [this] {
        if (! editing) return false;
        editing.reset();
        editor->setText (visage::String (""));
        files.clear();
        refresh();
        return true;
    };
    addChild (editor.get());
    mic = std::make_unique<Mic>();
    mic->onClick = [this] { dictate(); };
    addChild (mic.get());
    Hints::attach (*mic, "Speak instead of typing. Windows' own speech recognition writes what you say into the box.");

    for (auto* b : { &clear, &effort, &attachButton, &stop }) addChild (b);
    addChild (&plus);
    addChild (&close);
    close.setDisc (vc (Theme::raised()));
    close.setColour (vc (Theme::secondary()));
    close.setPressScale (0.88f);
    close.onClick = [this] { store.showClaude = false; store.changed(); };
    plus.setDisc (white (0.05f));
    plus.setColour (vc (Theme::secondary()));
    plus.onClick = [this] { agents.add(); editing.reset(); refresh(); };
    Hints::attach (plus, "Add another agent, to work on something else at the same time. Each can use a different model.");
    clear.onClick = [this] { agents.active().reset(); editing.reset(); refresh(); };
    stop.onClick = [this] { agents.active().stop(); refresh(); };
    effort.setIcon (Icon::chevronUpDown);
    effort.onClick = [this] { effortMenu(); };
    Hints::attach (effort, "Which assistant answers (Claude or DeepSeek), which model it uses, and how hard Claude thinks before it acts. Applies from the next message.");
    attachButton.onClick = [this] { attach(); };
    Hints::attach (attachButton, "Attach files for Claude to read: notes, a brief, a script, pictures, a PDF.");

    addChild (&dropMark);
    dropMark.setIgnoresMouseEvents (true, false);
    dropMark.setVisible (false);
    dropMark.onDraw() += [this] (visage::Canvas& c) {
        const float W = dropMark.width(), H = dropMark.height();
        c.setColor (vc (Theme::accent().opacity (0.08)));
        c.roundedRectangle (8, 8, W - 16, H - 16, 12);
        c.setColor (vc (Theme::accent()));
        c.roundedRectangleBorder (8, 8, W - 16, H - 16, 12, 2);
        drawText (c, "Drop to attach", 13, true, vc (Theme::accent()), 0, 0, W, H, visage::Font::kCenter);
    };
    // Agents work on their own threads: their news is drawn on the interface thread.
    auto life = alive;
    agents.onChange = [this, life] { visage::runOnEventThread ([this, life] { if (*life) refresh(); }); };
    token = store.listen ([this] { refresh(); });
    refresh();
}

ClaudePanel::~ClaudePanel() {
    *alive = false;
    dictation.stop();
    agents.onChange = nullptr;
    store.unlisten (token);
}

void ClaudePanel::beginEdit (const Uuid& id, const std::string& text, const std::vector<Path>& f) {
    editing = id;
    editor->setText (visage::String (text));
    files = f;
    editor->requestKeyboardFocus();
    refresh();
}

void ClaudePanel::send (const std::string& raw) {
    auto t = trim (raw);
    if (t.empty()) return;
    auto& agent = agents.active();
    // Settings are read here, on the interface thread, for the turn about to start.
    auto e = store.settings().string ("claudeEffort", "high");
    agent.effort = e == "low" || e == "medium" || e == "high" ? e : "high";
    agent.defaultModel = store.settings().string ("claudeModel", "claude-opus-5-5");
    agent.deepseek = deepseekChosen();
    agent.deepseekModel = store.settings().string ("deepseekModel");
    dictation.stop();
    auto with = files;
    editor->setText (visage::String (""));
    files.clear();
    if (editing) {
        auto id = *editing;
        editing.reset();
        agent.edit (id, t);
    } else agent.send (t, with);
    refresh();
}

void ClaudePanel::attach() {
#ifdef _WIN32
    std::vector<wchar_t> buffer (32768, L'\0');
    OPENFILENAMEW o {};
    o.lStructSize = sizeof (o);
    o.hwndOwner = (HWND) Look::nativeWindow();
    o.lpstrFile = buffer.data();
    o.nMaxFile = (DWORD) buffer.size();
    o.lpstrTitle = L"Choose files for Claude to read";
    o.Flags = OFN_ALLOWMULTISELECT | OFN_EXPLORER | OFN_FILEMUSTEXIST;
    if (! GetOpenFileNameW (&o)) return;
    std::filesystem::path dir (buffer.data());
    std::vector<std::filesystem::path> picked;
    const wchar_t* p = buffer.data() + wcslen (buffer.data()) + 1;
    if (! *p) picked.push_back (dir);
    for (; *p; p += wcslen (p) + 1) picked.push_back (dir / p);
    for (auto& f : picked) add (f);
    refresh();
#endif
}

void ClaudePanel::add (const Path& f) {
    std::error_code ec;
    if (std::filesystem::is_regular_file (f, ec) && std::find (files.begin(), files.end(), f) == files.end() && files.size() < 12) files.push_back (f);
}

void ClaudePanel::dropFiles (const std::vector<std::string>& paths) {
    showDrop (false);
    for (auto& p : paths) add (pathFrom (p));
    refresh();
}

void ClaudePanel::rename (int index) {
    if (index < 0 || index >= (int) tabs.size()) return;
    finishRename (false);
    renaming = index;
    renameBox = std::make_unique<visage::TextEditor>();
    renameBox->setFont (uiFont (11.5f));
    renameBox->setBackgroundRounding (13);
    renameBox->setMargin (10, 0);
    renameBox->setJustification (visage::Font::kLeft);
    renameBox->setMaxCharacters (18);
    renameBox->setText (visage::String (agents.list[(size_t) index]->name));
    renameBox->onEnterKey() = [this] { visage::runOnEventThread ([this, life = alive] { if (*life) finishRename (true); }); };
    renameBox->onEscapeKey() = [this] { visage::runOnEventThread ([this, life = alive] { if (*life) finishRename (false); }); };
    addChild (renameBox.get());
    layoutTabs();
    renameBox->selectAll();
    renameBox->requestKeyboardFocus();
}

void ClaudePanel::finishRename (bool keep) {
    if (! renameBox) return;
    if (keep && renaming >= 0 && renaming < (int) agents.list.size()) {
        auto name = trim (renameBox->text().toUtf8());
        if (! name.empty()) agents.list[(size_t) renaming]->name = name;
    }
    removeChild (renameBox.get());
    renameBox.reset();
    renaming = -1;
    refresh();
}

void ClaudePanel::dictate() {
    // Listening starts only here, from the button; the words heard go into the box as they come.
    auto life = alive;
    dictation.toggle (editor->text().toUtf8(), [this, life] (const std::string& text) {
        visage::runOnEventThread ([this, life, text] { if (*life) { editor->setText (visage::String (text)); editor->redraw(); } });
    }, [this, life] { visage::runOnEventThread ([this, life] { if (*life) refresh(); }); });
    refresh();
}

bool ClaudePanel::deepseekChosen() const { return DeepSeek::chosen (store.settings().string ("assistantBackend", "claude")); }

void ClaudePanel::fetchDeepSeekModels() {
    // DeepSeek's own list of models, asked for once the key is there (again if the key changes).
    const auto hint = Secrets::hint (Secrets::Key::deepseek).value_or ("");
    if (hint.empty() || hint == deepseekListedFor || deepseekAsking) return;
    auto key = Secrets::get (Secrets::Key::deepseek);
    if (! key) return;
    deepseekListedFor = hint;
    deepseekAsking = true;
    auto life = alive;
    std::thread ([this, life, k = *key] {
        std::vector<std::string> list;
        try { list = DeepSeek::models (k); } catch (...) {}
        visage::runOnEventThread ([this, life, list] { if (! *life) return; deepseekModels = list; deepseekAsking = false; });
    }).detach();
}

void ClaudePanel::effortMenu() {
    auto& agent = agents.active();
    const auto e = store.settings().string ("claudeEffort", "high");
    const auto m = agent.model.empty() ? store.settings().string ("claudeModel", "claude-opus-5-5") : agent.model;
    const bool deep = deepseekChosen();
    const auto dm = store.settings().string ("deepseekModel");
    visage::PopupMenu menu;
    menu.addOption (50, "Claude").select (! deep);
    menu.addOption (51, "DeepSeek").select (deep);
    menu.addBreak();
    if (deep) {
        if (! Secrets::has (Secrets::Key::deepseek)) menu.addOption (60, "Add a DeepSeek API Key\xe2\x80\xa6");
        else if (deepseekModels.empty()) menu.addOption (61, dm.empty() ? "The first one DeepSeek offers" : dm).enable (false);
        for (size_t i = 0; i < deepseekModels.size(); ++i)
            menu.addOption (100 + (int) i, deepseekModels[i]).select (deepseekModels[i] == dm || (dm.empty() && i == 0));
    } else {
        menu.addOption (1, "Low      Fastest and cheapest. Small, clear jobs").select (e == "low");
        menu.addOption (2, "Medium   A balance").select (e == "medium");
        menu.addOption (3, "High     Thinks longest. Best for fitting a whole film").select (e == "high");
        menu.addBreak();
        for (size_t i = 0; i < models().size(); ++i) menu.addOption (10 + (int) i, models()[i].second).select (models()[i].first == m);
    }
    auto listed = deepseekModels;
    menu.onSelection() = [this, listed] (int id) {
        if (id >= 1 && id <= 3) store.settings().set ("claudeEffort", id == 1 ? "low" : id == 2 ? "medium" : "high");
        if (id >= 10 && id < 10 + (int) models().size()) {
            // Each agent keeps its own model; the choice is also the starting point for new ones.
            agents.active().model = models()[(size_t) id - 10].first;
            store.settings().set ("claudeModel", models()[(size_t) id - 10].first);
        }
        if (id == 50 || id == 51) store.settings().set ("assistantBackend", id == 51 ? "deepseek" : "claude");
        if (id == 60) { store.showSettings = true; }
        if (id >= 100 && id < 100 + (int) listed.size()) store.settings().set ("deepseekModel", listed[(size_t) id - 100]);
        store.settings().save();
        store.changed();
        refresh();
    };
    menu.show (&effort);
}

void ClaudePanel::layoutTabs() {
    while (tabs.size() < agents.list.size()) {
        auto t = std::make_unique<Tab>();
        auto* raw = t.get();
        raw->onClick = [this, raw] {
            for (size_t i = 0; i < tabs.size(); ++i) if (tabs[i].get() == raw) agents.current = (int) i;
            editing.reset();
            refresh();
        };
        raw->onMenu = [this, raw] (const visage::MouseEvent&) {
            int index = -1;
            for (size_t i = 0; i < tabs.size(); ++i) if (tabs[i].get() == raw) index = (int) i;
            visage::PopupMenu m;
            m.addOption (2, "Rename\xE2\x80\xA6");
            m.addOption (1, "Close").enable (agents.list.size() > 1);
            m.onSelection() = [this, index] (int id) {
                if (id == 1) { finishRename (false); agents.remove (index); refresh(); }
                if (id == 2) rename (index);
            };
            m.show (raw);
        };
        addChild (raw);
        tabs.push_back (std::move (t));
    }
    while (tabs.size() > agents.list.size()) { removeChild (tabs.back().get()); tabs.pop_back(); }
    float x = pad;
    for (size_t i = 0; i < tabs.size(); ++i) {
        auto& t = *tabs[i];
        t.name = agents.list[i]->name;
        t.on = (int) i == agents.current;
        t.running = agents.list[i]->running();
        const float w = t.idealWidth();
        t.setBounds (x, headerH, w, 26);
        if ((int) i == renaming && renameBox) {
            const float rw = std::max (w, 130.0f);
            renameBox->setBounds (x, headerH, rw, 26);
            x += rw - w;
        }
        t.redraw();
        x += w + 6;
    }
    plus.setVisible ((int) agents.list.size() < Agents::most);
    plus.setBounds (x, headerH, 26, 26);
}

void ClaudePanel::refresh() {
    auto& agent = agents.active();
    const bool running = agent.running();
    clear.setVisible (! agent.entries().empty());
    stop.setVisible (running);
    effort.setVisible (! running);
    const bool deep = deepseekChosen();
    effort.setText (deep ? std::string ("DeepSeek") : capitalised (store.settings().string ("claudeEffort", "high")));
    editor->setDefaultText (visage::String (deep ? "Tell DeepSeek what to do with the sound" : "Tell Claude what to do with the sound"));
    if (deep) fetchDeepSeekModels();
    attachButton.setText (files.empty() ? "Attach" : "Attach (" + std::to_string (files.size()) + ")");
    layoutTabs();
    resized();
    // Follows the work: every new step, the Working line appearing, and switching agents all go to the end.
    auto count = agent.entries().size();
    const bool toEnd = count != shownCount || running != wasRunning || agents.current != shownAgent;
    shownCount = count; wasRunning = running; shownAgent = agents.current;
    const float h = entries->measure (scroll.width());
    scroll.setContentSize (scroll.width(), h);
    if (toEnd) scroll.scrollTo (0, std::max (0.0f, h - scroll.height()));
    entries->redraw();
    redraw();
}

void ClaudePanel::resized() {
    const float W = width(), H = height();
    close.setBounds (W - pad - 22, (headerH - 22) / 2, 22, 22);
    const float cw = clear.idealWidth();
    clear.setBounds (W - pad - 22 - 10 - cw, (headerH - 28) / 2, cw, 28);
    const float footer = 62 + 16 + 30 + 8 + 16 + (editing ? 20 : 0) + (files.empty() ? 0 : 0);
    const float top = headerH + tabsH;
    scroll.setBounds (0, top, W, std::max (0.0f, H - top - footer));
    entries->setBounds (0, 0, W, std::max (scroll.height(), entries->measure (W)));
    float y = H - footer + 16 + (editing ? 20 : 0);
    editor->setBounds (pad, y, W - 2 * pad, 62);
    y += 62 + 8;
    const float ew = effort.idealWidth() + 8;
    effort.setBounds (pad, y, ew, 30);
    stop.setBounds (pad, y, stop.idealWidth(), 30);
    const float x = pad + std::max (ew, stop.idealWidth()) + 8;
    attachButton.setBounds (x, y, attachButton.idealWidth(), 30);
    mic->setBounds (x + attachButton.idealWidth() + 8, y + 1, 28, 28);
}

void ClaudePanel::draw (visage::Canvas& c) {
    const float W = width(), H = height();
    Icons::draw (c, Icon::sparkle, pad, (headerH - 15) / 2, 15, 15, white (1), 1.3f);
    drawText (c, deepseekChosen() ? "DeepSeek" : "Claude", 15, true, white (1), pad + 22, 0, 120, headerH);
    const float footer = 62 + 16 + 30 + 8 + 16 + (editing ? 20 : 0);
    c.setColor (black (0.2f));
    c.rectangle (0, H - footer, W, footer);
    if (editing)
        drawText (c, "Changing an earlier message. Claude answers again from there. Esc cancels.", 11.5f, false, vc (Theme::accent()), pad, H - footer + 10, W - 2 * pad, 20);
    auto heard = dictation.problem();
    if (heard) drawText (c, *heard, 11, false, vc (Theme::danger()), pad, H - footer + (editing ? 10 : -2), W - 2 * pad, 16);
    drawText (c, dictation.listening() ? "Listening" : "Return to send", 11, false, vc (Theme::tertiary()), pad, H - 16 - 30, W - 2 * pad, 30, visage::Font::kRight);
    if (agents.active().running()) redraw();   // keeps the Working dots moving while Claude works
}

void ClaudePanel::showDrop (bool on) {
    dropping = on;
    dropMark.setVisible (on);
    if (on) dropMark.setBounds (0, 0, width(), height());
    dropMark.redraw();
}

// MARK: - The side slot

/// The inspector, or the Claude panel while store.showClaude is set.
class ClaudeHost::Side : public visage::Frame {
public:
    Side (Store& s, Agents& a, std::unique_ptr<visage::Frame> i) : store (s), claude (s, a), inspector (std::move (i)) {
        addChild (&claude);
        if (inspector) addChild (inspector.get());
        token = store.listen ([this] { sync(); });
        last = store.selection;
        sync();
    }
    ~Side() override { store.unlisten (token); }
    void setInspector (std::unique_ptr<visage::Frame> f) {
        if (inspector) removeChild (inspector.get());
        inspector = std::move (f);
        if (inspector) addChild (inspector.get());
        resized();
        sync();
    }
    void resized() override {
        claude.setBounds (0, 0, width(), height());
        if (inspector) inspector->setBounds (0, 0, width(), height());
    }
    void sync() {
        // Selecting something puts the assistant away, unless an agent is at work (Store.swift).
        if (! (store.selection == last)) {
            last = store.selection;
            if (store.selection.kind != Selection::Kind::none && store.showClaude && ! claude.busyAgents()) { store.showClaude = false; }
        }
        claude.setVisible (store.showClaude);
        if (inspector) inspector->setVisible (! store.showClaude);
    }

private:
    Store& store;
    ClaudePanel claude;
    std::unique_ptr<visage::Frame> inspector;
    Selection last;
    int token = 0;
};

ClaudeHost::ClaudeHost (Store& s) : store (s) {
    agentList = std::make_unique<Agents> (s);
    // The commands run store changes on the interface thread.
    cmd::uiThread = std::this_thread::get_id();
    cmd::post = [] (std::function<void()> f) { visage::runOnEventThread (std::move (f)); };
    ElevenLabs::setting = [&s] (const std::string& key, const std::string& fallback) {
        std::string out = fallback;
        cmd::onUi ([&] { out = s.settings().string (key, fallback); });
        return out;
    };
    server = std::make_unique<ControlServer> (agentList->commands);
    connectInspectorHooks (*agentList);
}

ClaudeHost::~ClaudeHost() {
    disconnectInspectorHooks();
    server.reset();
    cmd::post = nullptr;
    ElevenLabs::setting = nullptr;
}

std::unique_ptr<visage::Frame> ClaudeHost::makeSide (std::unique_ptr<visage::Frame> inspector) {
    auto f = std::make_unique<Side> (store, *agentList, std::move (inspector));
    side = f.get();
    return f;
}

void ClaudeHost::setInspector (std::unique_ptr<visage::Frame> f) {
    if (side) side->setInspector (std::move (f));
}

} // namespace mt
