#pragma once
#include "config/settings.hpp"

void CleanupRestoredImage(const std::filesystem::path &program);
bool InstallLaunchOptions(const config::Settings &settings, const std::filesystem::path &original);
