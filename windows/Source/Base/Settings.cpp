#include "Settings.h"

namespace mt {

Settings::Settings (Path f) : file (std::move (f)) {
    if (auto text = readText (file)) {
        auto v = Json::parse (*text, nullptr, false);
        if (v.is_object()) values = v;
    }
}

Settings::~Settings() { save(); }

std::string Settings::string (const std::string& k, const std::string& fallback) const {
    auto it = values.find (k);
    return it != values.end() && it->is_string() ? it->get<std::string>() : fallback;
}
double Settings::number (const std::string& k, double fallback) const {
    auto it = values.find (k);
    return it != values.end() && it->is_number() ? it->get<double>() : fallback;
}
bool Settings::flag (const std::string& k, bool fallback) const {
    auto it = values.find (k);
    return it != values.end() && it->is_boolean() ? it->get<bool>() : fallback;
}
bool Settings::has (const std::string& k) const { return values.contains (k); }

void Settings::set (const std::string& k, Json v) {
    if (values.contains (k) && values[k] == v) return;
    values[k] = std::move (v);
    touched.insert (k); removed.erase (k);
    dirty = true;
}
void Settings::remove (const std::string& k) { if (values.erase (k)) { removed.insert (k); touched.erase (k); dirty = true; } }

void Settings::save() {
    if (! dirty) return;
    // Another window or tool may have written the file since: keep its keys, and let the ones set here win.
    Json merged = Json::object();
    if (auto text = readText (file)) {
        auto v = Json::parse (*text, nullptr, false);
        if (v.is_object()) merged = v;
    }
    for (auto& k : touched) if (values.contains (k)) merged[k] = values[k];
    for (auto& k : removed) merged.erase (k);
    if (writeTextAtomic (file, merged.dump (2))) {
        values = merged;
        touched.clear(); removed.clear();
        dirty = false;
    }
}

} // namespace mt
