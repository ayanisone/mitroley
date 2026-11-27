// Settings remembered between launches (the Mac keeps these in UserDefaults). One JSON file in the app data folder.
#pragma once
#include "Base.h"
#include <set>

namespace mt {

class Settings {
public:
    explicit Settings (Path file);
    ~Settings();

    std::string string (const std::string& key, const std::string& fallback = {}) const;
    double number (const std::string& key, double fallback = 0) const;
    bool flag (const std::string& key, bool fallback = false) const;
    bool has (const std::string& key) const;

    void set (const std::string& key, Json value);
    void remove (const std::string& key);
    /// Writes the file if anything changed since the last save.
    void save();

private:
    Path file;
    Json values = Json::object();
    std::set<std::string> touched, removed;   // what this instance changed since it last saved
    bool dirty = false;
};

} // namespace mt
