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
    dirty = true;
}
void Settings::remove (const std::string& k) { if (values.erase (k)) dirty = true; }

void Settings::save() {
    if (! dirty) return;
    if (writeTextAtomic (file, values.dump (2))) dirty = false;
}

} // namespace mt
