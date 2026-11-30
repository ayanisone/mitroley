// File > Dub Into Other Languages (Dubbing.swift DubSheet): choose what to dub from and the languages, then follow
// each language's job. ElevenLabs does the dubbing (ops::dub); every language arrives on its own Voice-over track.
// The jobs outlive the sheet, as the Mac keeps them on the store: close it and open it again to see how they are doing.
#pragma once
#include "Sheet.h"
#include "Commands/Session.h"
#include <mutex>
#include <set>

namespace mt {

class DubSheet : public Sheet {
public:
    explicit DubSheet (Store&);
    ~DubSheet() override;
    void confirm() override;

    /// The jobs of the last Dub (Store.dubJobs), shared by every sheet that opens.
    struct Jobs {
        std::mutex lock;
        std::vector<ops::DubJob> list;
        bool working = false;
    };
    static Jobs& jobs();

private:
    class Languages;
    class JobList;
    void start();
    void refresh();
    std::vector<std::pair<std::optional<Uuid>, std::string>> sources;
    std::optional<Uuid> source;
    std::set<std::string> chosen;
    std::unique_ptr<Picker> from;
    Field search { "Find a language" };
    std::unique_ptr<Languages> languages;
    std::unique_ptr<JobList> list;
    PillButton close { "Cancel" }, go { "Dub", true };
    visage::Frame buttons;
    int token = 0;
};

} // namespace mt
