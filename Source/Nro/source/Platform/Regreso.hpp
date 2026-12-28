// Copyright (C) 2026 OH! QUÉ BACÁN - https://github.com/ohquebacan
// Part of OQB Remote Play, based on NX Remote Play by ElectroTamp.
// Free software under the GNU GPL version 2 (see LICENSE). Copies and modified versions must keep this notice.
#pragma once
#include <cstring>
#include <string>
#include <sys/stat.h>

// The app that opened this one, so leaving goes back to it. OQB Updater passes --volver "sdmc:/switch/OQB-updater.nro".
// Empty when it was opened from the homebrew menu or its own icon.
namespace Regreso
{
inline std::string Buscar(int argc, char **argv)
{
    for (int i = 1; i + 1 < argc; ++i)
    {
        if (!argv[i] || !argv[i + 1] || std::strcmp(argv[i], "--volver") != 0)
            continue;
        const std::string path = argv[i + 1];
        struct stat info;
        if (path.rfind("sdmc:/", 0) == 0 && path.size() > 10 && path.compare(path.size() - 4, 4, ".nro") == 0 &&
            path.find('"') == std::string::npos && stat(path.c_str(), &info) == 0)
            return path;
    }
    return {};
}
} // namespace Regreso
