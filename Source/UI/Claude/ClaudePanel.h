// The Claude panel (ClaudePanel in Panels.swift): one tab per agent (up to four), the conversation with each step
// Claude takes, the starters, the box to type in (Return sends, Shift+Return starts a new line), effort and model,
// files to attach, and the setup command for driving momolay from Claude Code. Ctrl+K shows it in the side slot.
#pragma once

#include "UI/Look/Controls.h"
#include "UI/Look/Scroller.h"
#include "Commands/Agent.h"
#include "Commands/ControlServer.h"

namespace mt {

class ClaudePanel : public visage::Frame {
public:
    ClaudePanel (Store&, Agents&);
    ~ClaudePanel() override;
    void draw (visage::Canvas&) override;
    void resized() override;

    static const std::vector<std::string>& starters();
    /// claude mcp add momolay -- "<folder of momolay.exe>\momolay-mcp.exe"
    static std::string setupCommand();
    bool busyAgents() const { return agents.anyRunning(); }
    /// Puts an earlier message of yours back in the box, to change it and ask again from there.
    void beginEdit (const Uuid& entry, const std::string& text, const std::vector<Path>& files);

private:
    class Entries;
    class Tab;
    class Editor;
    void refresh();
    void send (const std::string& text);
    void attach();
    void effortMenu();
    void layoutTabs();

    Store& store;
    Agents& agents;
    std::unique_ptr<Entries> entries;
    ScrollView scroll;
    std::unique_ptr<Editor> editor;
    std::vector<std::unique_ptr<Tab>> tabs;
    IconButton plus { Icon::plus, 10 }, close { Icon::xmark, 9 };
    PillButton clear { "Clear" }, effort { "High" }, attachButton { "Attach" }, stop { "Stop" };
    std::vector<Path> files;
    std::optional<Uuid> editing;
    int token = 0;
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);
    size_t shownCount = 0;
    bool wasRunning = false;
    int shownAgent = -1;
};

/// What MainWindow keeps for Claude: the agents, the control server for the MCP bridge, and the side panel that shows
/// the inspector or the Claude panel (store.showClaude).
class ClaudeHost {
public:
    explicit ClaudeHost (Store&);
    ~ClaudeHost();
    /// The frame to hold in the side slot. `inspector` is what shows while the Claude panel is away.
    std::unique_ptr<visage::Frame> makeSide (std::unique_ptr<visage::Frame> inspector);
    /// Gives the side frame a new inspector (MainWindow::setSide).
    void setInspector (std::unique_ptr<visage::Frame>);
    Agents& agents() { return *agentList; }

private:
    class Side;
    Store& store;
    std::unique_ptr<Agents> agentList;
    std::unique_ptr<ControlServer> server;
    Side* side = nullptr;
};

} // namespace mt
