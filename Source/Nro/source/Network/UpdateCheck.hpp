// Modified by OH! QUÉ BACÁN (https://github.com/ohquebacan) in December 2026 for OQB Remote Play; see CAMBIOS-OQB.md.
#pragma once
#include <string>

// Asks GitHub for the newest published release and compares its tag with this build's version.
// The desktop app, the Android app and the web page make the same check (COMPATIBILITY.md "Update check").
namespace Network::UpdateCheck
{
// This app is published in the OH! QUE BACAN fork, not in the original project.
constexpr const char *ReleasesPage = "https://github.com/ohquebacan/NX-Remote-Play/releases";
// The original project, by ElectroTamp. Its QR code is in SceneHost.cpp (CodigoOriginal).
constexpr const char *OriginalPage = "https://github.com/ElectroTamp/NX-Remote-Play";
// Number of this edition: the N of the "+oqb.N" at the end of its release tag. Raise it with every release.
constexpr int Edition = 9;
std::string FullVersion();

enum class State
{
    NotChecked,
    Checking,
    UpToDate,
    Available,
    Failed
};

// Starts one background check; a call while a check is running does nothing.
void Start();
State Current();
// The newer version (without a leading "v") once Current() is Available.
std::string Latest();
const char *StatusText();
// Cancels a running check and waits for its thread (the app is exiting).
void Join();

// Semantic version order: 1 when a is newer, -1 when older, 0 when equal; -2 when either is not a version.
// A leading "v" and any "+build" suffix are ignored; a pre-release such as -beta.2 sorts before its release.
int Compare(const std::string &a, const std::string &b);
// The newest version tag in a GitHub release-list JSON body (drafts skipped), or "" when there is none.
std::string NewestTag(const std::string &json);
} // namespace Network::UpdateCheck
