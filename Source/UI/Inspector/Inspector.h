// The inspector down the right side (Inspector.swift): the panel for whatever is selected (a clip, a track, a scene,
// a space, a group) or the session when nothing is. It scrolls under thin glass bars, and opens the mixer's own
// panels (the room panner, the sidechain) beside a control when asked.
// The panel is built once per shape: a new selection, or a change that adds or takes away rows. Any other change
// only brings the rows up to date, so a slider being dragged or a box being typed in is never pulled from under the hand.
#pragma once

#include "Form.h"
#include "UI/Look/Scroller.h"
#include "UI/Mixer/MixerCommon.h"

namespace mt {

class InspectorView : public visage::Frame, public mixer::Host {
public:
    explicit InspectorView (Store&);
    ~InspectorView() override;
    void resized() override;
    void draw (visage::Canvas&) override {}

    /// Opens the film picker (PicturePane::chooseVideo). Set by whoever mounts the inspector.
    std::function<void()> chooseVideo;

    // mixer::Host: the room panner and other mixer panels opened from here float over the window.
    void showBubble (const visage::Frame*, const std::string&, visage::Point) override;
    void popover (const visage::Frame* from, visage::Bounds anchor, std::unique_ptr<visage::Frame> panel) override;
    void closePopover() override;
    void ask (const visage::Frame* from, visage::Bounds anchor, const std::string& title, const std::string& info,
              const std::string& value, std::function<void (std::string)> answer) override;

    /// State the panels keep between builds (SwiftUI @State): what is typed but not yet used, counts, lengths.
    struct Local {
        Uuid clip;                              // the clip newLength belongs to
        std::optional<double> newLength;
        int moreCount = 2, takes = 3;
        bool loop = false;
        Uuid loopFor;                           // the track `loop` was set for (on appear: ambience loops)
        std::string prompt, surface, line;
        std::optional<Uuid> auditioning;
        bool composing = false, working = false, speaking = false;
    } local;

    Store& store;
    /// Builds again on the next turn of the event loop (after the click that asked for it is over).
    void rebuildSoon();
    /// Says that a hook is not set yet, in the toast.
    void notReady (const std::string& what);
    /// The setting kept between launches (AppStorage) with a fallback.
    double setting (const std::string& key, double fallback);
    void setSetting (const std::string& key, double v);

private:
    void storeChanged();
    void rebuild();
    void layoutForm();
    std::string shape() const;

    class Layer;
    ScrollView scroll;
    std::unique_ptr<insp::Form> form;
    std::unique_ptr<Layer> layer;
    visage::Palette palette;
    std::string built;
    Uuid lastId;
    int token = 0;
    bool pending = false;
    float formHeight = 0;
};

namespace insp {
/// The panels, each added row by row to the form (Inspector.swift, MoreUI.swift, Voice.swift).
void sessionPanel (InspectorView&, Form&);
void clipPanel (InspectorView&, Form&, const Uuid&);
void trackPanel (InspectorView&, Form&, const Uuid&);
void scenePanel (InspectorView&, Form&, const Uuid&);
void spacePanel (InspectorView&, Form&, const Uuid&);
void groupPanel (InspectorView&, Form&, const Uuid&);
/// What makes each panel's shape: when this changes the panel is built again.
std::string sessionShape (const Store&);
std::string clipShape (const Store&, const Uuid&, const InspectorView::Local&);
std::string trackShape (const Store&, const Uuid&, const InspectorView::Local&);
std::string sceneShape (const Store&, const Uuid&);
std::string spaceShape (const Store&, const Uuid&);
std::string groupShape (const Store&, const Uuid&);
/// Asks for a file with the system's open box. Empty when cancelled.
Path chooseFile (const wchar_t* filter, const wchar_t* title);
/// Panels.importAudio: a sound file onto a track at the playhead.
void importAudio (InspectorView&, const Uuid& track);
}

} // namespace mt
