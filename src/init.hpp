#pragma once
namespace config {
    struct Settings;
}
namespace init {
    void install();
    void installEngine(const config::Settings &settings);
}
