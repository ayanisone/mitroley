#pragma once
#include <JuceHeader.h>
#include "Store.h"

namespace mt {

/// The whole window (MainView.swift): backdrop behind everything; the library browser down the left; the picture
/// top centre with its tool strip and floating transport; the timeline under it; the dock (mixer or library) under
/// that; the inspector or Claude panel down the right.
class MainContent : public juce::Component, private juce::ChangeListener {
public:
    explicit MainContent (Store&);
    ~MainContent() override;
    void paint (juce::Graphics&) override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;

    Store& store;

private:
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    std::unique_ptr<juce::Component> backdrop, browser, picture, timeline, dock, side;
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainContent)
};

class MainWindow : public juce::DocumentWindow {
public:
    MainWindow (const juce::String& name, const juce::String& sessionToOpen);
    void closeButtonPressed() override;
private:
    Store store;
};

} // namespace mt
