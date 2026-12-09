// Settings (Panels.swift SettingsSheet): the ElevenLabs, Anthropic, DeepSeek and Sarvam keys and models (and which service
// writes the subtitles in English), the format new sessions are
// mixed for, where exports go and how often to save, the theme picker with its motion level, the mixer, slider and
// cable looks, and the hint switches. Keys are checked for their shape before they are stored (Services/Secrets.h).
#pragma once
#include "Sheet.h"

namespace mt {

class ThemePicker;

class SettingsSheet : public Sheet {
public:
    explicit SettingsSheet (Store&);
    ~SettingsSheet() override;
    void opened() override;
    void confirm() override { save(); }
    void resized() override;

private:
    void save();
    std::string pref (const std::string& key, const std::string& fallback) const;
    void setPref (const std::string& key, Json v);
    Field eleven { "", true }, anthropic { "", true }, sarvam { "", true }, deepseek { "", true };
    std::unique_ptr<Picker> elevenModel, elevenMusic, elevenFormat, defaultFormat, autosave, mixerStyle, cables, arrangement, sliders, claudeModel, subtitleBy, assistant, deepseekModel;
    /// DeepSeek's own list of models, asked for when the sheet opens with its key saved.
    void listDeepSeekModels();
    std::shared_ptr<bool> alive = std::make_shared<bool> (true);
    mixer::Switch startupSound, pointer, hintBox, hoverHelp, showCables, vitals;
    std::unique_ptr<ThemePicker> themes;
    PillButton exportsChoose { "Choose\xe2\x80\xa6" }, exportsDefault { "Default" }, cancel { "Cancel" }, saveButton { "Save", true };
    visage::Frame buttons;
    std::optional<std::string> elevenProblem, anthropicProblem, sarvamProblem, deepseekProblem;
    std::string saved;
};

} // namespace mt
