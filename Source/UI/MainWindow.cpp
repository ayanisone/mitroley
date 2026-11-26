#include "MainWindow.h"

namespace mt {

namespace {
/// Stands in for a part of the window that has not been ported yet.
struct Placeholder : juce::Component {
    explicit Placeholder (juce::String n) : name (std::move (n)) {}
    void paint (juce::Graphics& g) override {
        g.setColour (juce::Colours::white.withAlpha (0.06f));
        g.fillRoundedRectangle (getLocalBounds().toFloat().reduced (3), 10);
        g.setColour (juce::Colours::white.withAlpha (0.35f));
        g.drawText (name, getLocalBounds(), juce::Justification::centred);
    }
    juce::String name;
};
}

MainContent::MainContent (Store& s) : store (s) {
    for (auto [slot, name] : std::initializer_list<std::pair<std::unique_ptr<juce::Component>*, const char*>> {
             { &browser, "Library" }, { &picture, "Picture" }, { &timeline, "Timeline" }, { &dock, "Mixer" }, { &side, "Inspector" } }) {
        *slot = std::make_unique<Placeholder> (name);
        addAndMakeVisible (slot->get());
    }
    store.addChangeListener (this);
    setWantsKeyboardFocus (true);
    setSize (1440, 900);
}

MainContent::~MainContent() { store.removeChangeListener (this); }

void MainContent::paint (juce::Graphics& g) { g.fillAll (juce::Colour (0xff15161a)); }

void MainContent::resized() {
    auto r = getLocalBounds();
    if (store.browser) browser->setBounds (r.removeFromLeft (300)); else browser->setBounds ({});
    if (store.sideOpen()) side->setBounds (r.removeFromRight (320)); else side->setBounds ({});
    picture->setBounds (r.removeFromTop (r.getHeight() * 40 / 100));
    if (store.dock.isNotEmpty()) dock->setBounds (r.removeFromBottom (r.getHeight() * 45 / 100)); else dock->setBounds ({});
    timeline->setBounds (r);
}

bool MainContent::keyPressed (const juce::KeyPress& k) {
    if (k == juce::KeyPress::spaceKey) { store.togglePlay(); return true; }
    if (k == juce::KeyPress ('z', juce::ModifierKeys::ctrlModifier, 0)) { store.undo(); return true; }
    if (k == juce::KeyPress ('z', juce::ModifierKeys::ctrlModifier | juce::ModifierKeys::shiftModifier, 0)) { store.redo(); return true; }
    return false;
}

void MainContent::changeListenerCallback (juce::ChangeBroadcaster*) { resized(); repaint(); }

MainWindow::MainWindow (const juce::String& name, const juce::String& sessionToOpen)
    : DocumentWindow (name, juce::Colour (0xff15161a), DocumentWindow::allButtons) {
    if (sessionToOpen.isNotEmpty()) store.open (juce::File (sessionToOpen));
    else if (auto last = store.settings().getValue ("lastSession"); last.isNotEmpty() && juce::File (last).getChildFile ("project.json").existsAsFile())
        store.open (juce::File (last));
    setUsingNativeTitleBar (true);
    setContentOwned (new MainContent (store), true);
    setResizable (true, true);
    setResizeLimits (960, 600, 10000, 10000);
    centreWithSize (getWidth(), getHeight());
    setVisible (true);
}

void MainWindow::closeButtonPressed() { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }

} // namespace mt
