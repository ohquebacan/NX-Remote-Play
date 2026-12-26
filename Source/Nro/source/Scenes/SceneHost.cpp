#include "Scenes.hpp"
#include "Common.hpp"
#include "Estilo.hpp"
#include "Idioma.hpp"
#include "../Network/RendezvousClient.hpp"
#include "../Network/ConnectorMedia.hpp"
#include "../Network/LogExport.hpp"
#include "../Network/UpdateCheck.hpp"
#include "../Network/Announcements.hpp"
#include "../Network/ViewerName.hpp"
#include "../Network/DeviceId.hpp"
#include "../Network/DeviceKey.hpp"
#include "../ipc.h"
#include "../HostProtocol/server_config.h"
#include "../Platform/fs.hpp"

#include <cstdlib>
#include <cstdio>
#include <cctype>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <strings.h>
#include <string>
#include <vector>

// PadState/HidNpadButton_*/padGetStickPos for RenderConnectorPlayback()'s
// controller-passthrough combo (real Switch NRO build only, no libnx build
// for either preview).
#include <switch.h>

namespace
{
using namespace Estilo;
using Idioma::L;
using Idioma::Tr;

enum class Page
{
    Home,
    Connect,
    Host,
    Settings, // your name, server, patches, logs and version
    Viewers,  // one player of the room
    Trusted,
    ConnectorPlayback
};


Page currentPage = Page::Home;
char connectSessionId[6] = {};
char connectPassword[6] = {};
bool serverPageFresh = true;
// Host screen's IPC session to the sysmodule - held open for as long as the
// Host screen is on-screen instead of reconnecting every single frame (see
// RenderHost()/CloseHostingConnection() below). A fresh smGetService() every
// frame was hammering the local IPC server at ~60 connects/sec (visible as
// nonstop "client connected"/"client sent Close" spam in a UDP debug log)
// and starving the render loop enough to visibly lag hover/focus updates.
bool g_hostingConnected = false;
// The CURRENT server ("host:port"): filled from the sysmodule at startup (InitHost) and updated when Save succeeds.
char g_serverDisplay[64] = "...";


// Number of patch files on the SD card, counted when the screen is opened.
int systemPatchFileCount = 0;
void RefreshSystemPatchStatus()
{
    systemPatchFileCount = 0;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(SDMC "/atmosphere/exefs_patches/am/", ec), end; !ec && it != end;
         it.increment(ec))
        if (it->path().extension() == ".ips")
            ++systemPatchFileCount;
}


const std::string LastJoinConfigPath = std::string(SDMC) + "/config/nxremoteplay/last_join.txt";
const std::string NicknameConfigPath = std::string(SDMC) + "/config/nxremoteplay/nickname.txt";
const std::string FavoritesConfigPath = std::string(SDMC) + "/config/nxremoteplay/favorites.txt";
const std::string ControllerEnabledConfigPath = std::string(SDMC) + "/config/nxremoteplay/controller_enabled.txt";
const std::string DeviceIdConfigPath = std::string(SDMC) + "/config/nxremoteplay/device_id.txt";
const std::string DeviceKeyConfigPath = std::string(SDMC) + "/config/nxremoteplay/device_key.txt";

// Small settings files on the SD card. A missing file or a failed read/write is never fatal: the setting
// just keeps its default.
bool ReadSdText(const std::string &path, std::string &out)
{
    try
    {
        if (!fs::Exists(path))
            return false;
        auto bytes = fs::OpenFile(path);
        out.assign(bytes.begin(), bytes.end());
        return true;
    }
    catch (...)
    {
        return false;
    }
}

void WriteSdText(const std::string &path, const std::string &text)
{
    try
    {
        fs::CreateDir(SDMC "/config/nxremoteplay/");
        fs::WriteFile(path, std::vector<u8>(text.begin(), text.end()));
    }
    catch (...)
    {
    }
}

// The system keyboard for free text (names). False when it was cancelled.
bool EditTextWithKeyboard(const char *header, const char *guide, std::string &text, int maxChars)
{
    SwkbdConfig kbd;
    if (R_FAILED(swkbdCreate(&kbd, 0)))
        return false;
    swkbdConfigMakePresetDefault(&kbd);
    swkbdConfigSetHeaderText(&kbd, header);
    swkbdConfigSetGuideText(&kbd, guide);
    swkbdConfigSetInitialText(&kbd, text.c_str());
    swkbdConfigSetStringLenMax(&kbd, (u32)maxChars);
    char result[ViewerName::MaxBytes + 4] = {};
    const bool ok = R_SUCCEEDED(swkbdShow(&kbd, result, sizeof(result)));
    swkbdClose(&kbd);
    if (ok)
        text = result;
    return ok;
}

// ---- Nickname: the name the console you join shows for this Switch (empty = this console's own nickname) ----
std::string g_nickname;
std::string g_consoleNickname;

std::string EffectiveViewerName()
{
    return g_nickname.empty() ? g_consoleNickname : g_nickname;
}

void LoadNickname()
{
    if (R_SUCCEEDED(setsysInitialize()))
    {
        SetSysDeviceNickName name = {};
        if (R_SUCCEEDED(setsysGetDeviceNickname(&name)))
            g_consoleNickname = ViewerName::Clean(std::string(name.nickname, strnlen(name.nickname, sizeof(name.nickname))));
        setsysExit();
    }
    std::string text;
    if (ReadSdText(NicknameConfigPath, text))
        g_nickname = ViewerName::Clean(text.substr(0, text.find_first_of("\r\n")));
}

// This Switch's device ID as a viewer (Network/DeviceId.hpp): read, or made once and saved.
void LoadDeviceId()
{
    DeviceId::Id id{};
    std::string text;
    if (!ReadSdText(DeviceIdConfigPath, text) || !DeviceId::Parse(text, id))
    {
        randomGet(id.data(), id.size());
        if (!DeviceId::Valid(id))
            id[0] = 1;
        WriteSdText(DeviceIdConfigPath, DeviceId::Format(id) + "\n");
    }
    Network::Rendezvous::Connector::SetDeviceId(id.data());
    DeviceKey::Load(DeviceKeyConfigPath);
}

void EditNickname()
{
    std::string text = g_nickname;
    if (!EditTextWithKeyboard(L("Tu nombre en la otra Switch", "Your name on the other Switch"), L("Vacío: el nombre de esta consola", "Empty: this console's own name"), text,
                              ViewerName::MaxChars))
        return;
    g_nickname = ViewerName::Clean(text);
    WriteSdText(NicknameConfigPath, g_nickname + "\n");
}

// ---- Favorites: saved consoles (name + Session ID + Password) for one-tap joining ----
// One per line: ID, Password, name, separated by tabs. Saving an ID that is already there updates it.
struct Favorite
{
    std::string id, password, name;
};
std::vector<Favorite> g_favorites;

void LoadFavorites()
{
    g_favorites.clear();
    std::string text;
    if (!ReadSdText(FavoritesConfigPath, text))
        return;
    size_t start = 0;
    while (start < text.size())
    {
        size_t end = text.find('\n', start);
        if (end == std::string::npos)
            end = text.size();
        std::string line = text.substr(start, end - start);
        start = end + 1;
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        const size_t tab1 = line.find('\t');
        const size_t tab2 = tab1 == std::string::npos ? std::string::npos : line.find('\t', tab1 + 1);
        if (tab2 == std::string::npos)
            continue;
        Favorite fav{line.substr(0, tab1), line.substr(tab1 + 1, tab2 - tab1 - 1), ViewerName::Clean(line.substr(tab2 + 1))};
        if (fav.id.empty() || fav.id.size() > 5 || fav.password.size() > 5)
            continue;
        if (fav.name.empty())
            fav.name = fav.id;
        g_favorites.push_back(fav);
    }
}

void SaveFavorites()
{
    std::string text;
    for (const Favorite &fav : g_favorites)
        text += fav.id + "\t" + fav.password + "\t" + fav.name + "\n";
    WriteSdText(FavoritesConfigPath, text);
}

// ---- Controller: On/Off in the stream menu, remembered across launches (absent file = on) ----
bool LoadControllerEnabled()
{
    std::string text;
    return !ReadSdText(ControllerEnabledConfigPath, text) || text.empty() || text[0] != '0';
}

void SaveControllerEnabled(bool enabled)
{
    WriteSdText(ControllerEnabledConfigPath, enabled ? "1\n" : "0\n");
}

// Last-used Connector Session ID/Password (, QoL requirement: don't
// make the user retype the same code every time - matters for repeat testing
// and for anyone who joins the same console regularly). Same "never let a
// failed SD read/write take the render loop down" philosophy as
// ReadPersistedHostingEnabledFromSd/WritePersistedHostingEnabledToSd above -
// this is a convenience feature, not something that should ever be able to
// crash the app if the file is missing or the SD card hiccups. Purely a
// UI-side convenience file; the Connector networking code itself
// (RendezvousClient.cpp) never reads it.
void ReadLastJoinFromSd()
{
    try
    {
        if (!fs::Exists(LastJoinConfigPath))
            return;
        auto bytes = fs::OpenFile(LastJoinConfigPath);
        std::string text(bytes.begin(), bytes.end());

        auto extract = [&](const char *key, char *out, size_t outSize) {
            auto pos = text.find(key);
            if (pos == std::string::npos)
                return;
            pos += strlen(key);
            auto end = text.find_first_of("\r\n", pos);
            std::string value = text.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
            if (value.size() < outSize)
                strcpy(out, value.c_str());
        };
        extract("id=", connectSessionId, sizeof(connectSessionId));
        extract("password=", connectPassword, sizeof(connectPassword));
    }
    catch (...)
    {
    }
}

void WriteLastJoinToSd()
{
    try
    {
        char buf[32];
        int n = snprintf(buf, sizeof(buf), "id=%s\npassword=%s\n", connectSessionId, connectPassword);
        fs::CreateDir(SDMC "/config/nxremoteplay/");
        fs::WriteFile(LastJoinConfigPath, std::vector<u8>(buf, buf + n));
    }
    catch (...)
    {
    }
}

// Direct SD-card fallback for the hosting-enabled toggle, independent of any
// live IPC connection to the sysmodule. Reads/writes the exact same file
// (`/config/nxremoteplay/hosting_enabled.txt`) the sysmodule's own
// the host persistence code use - same path,
// same "absent/non-'0' = on" convention - so both sides always agree
// regardless of which one last wrote it. This exists specifically so
// turning hosting on/off from the NRO works even when NxRemotePlay/the sysmodule
// isn't currently reachable (can't reach it -> can't send live IPC -> the
// toggle would otherwise be either invisible or a no-op), per explicit user
// direction: this is meant to be a simple persistent setting, not something
// that only works while a live session happens to be up.
const std::string HostingEnabledConfigPath = std::string(SDMC) + "/config/nxremoteplay/hosting_enabled.txt";

bool ReadPersistedHostingEnabledFromSd()
{
    // fs::Exists() itself (std::filesystem::exists) is not exception-safe in
    // its own right - wrapping it too, not just the OpenFile call below, so
    // nothing in this path can ever throw out of the render loop.
    try
    {
        if (!fs::Exists(HostingEnabledConfigPath))
            return true;
        auto bytes = fs::OpenFile(HostingEnabledConfigPath);
        return bytes.empty() || bytes[0] != '0';
    }
    catch (...)
    {
        return true;
    }
}

void WritePersistedHostingEnabledToSd(bool enabled)
{
    // A failed write here must never take the whole app down mid-frame - an
    // uncaught exception from fs::WriteFile (or CreateDir) would propagate
    // straight out of the ImGui render loop with nothing above it to catch
    // it. Matches this project's own established philosophy for this exact
    // file on the sysmodule side (host persistence: "failures
    // are logged but not fatal, since a failed persist just means the next
    // boot falls back to the last successfully-persisted value").
    try
    {
        fs::CreateDir(SDMC "/config/nxremoteplay/");
        fs::WriteFile(HostingEnabledConfigPath, {static_cast<u8>(enabled ? '1' : '0')});
    }
    catch (...)
    {
    }
}

// Whether an open room that nobody uses closes by itself. The module reads this file when the five minutes are over;
// absent = it closes. Kept here so that the page does not read the SD card every frame.
const std::string AutoClosePath = std::string(SDMC) + "/config/nxremoteplay/auto_close.txt";
int g_autoClose = -1;
bool AutoClose()
{
    if (g_autoClose < 0)
        try
        {
            g_autoClose = 1;
            if (fs::Exists(AutoClosePath))
            {
                const auto bytes = fs::OpenFile(AutoClosePath);
                g_autoClose = bytes.empty() || bytes[0] != '0';
            }
        }
        catch (...)
        {
        }
    return g_autoClose != 0;
}
bool SetAutoClose(bool on)
{
    try
    {
        fs::CreateDir(SDMC "/config/nxremoteplay/");
        fs::WriteFile(AutoClosePath, {static_cast<u8>(on ? '1' : '0')});
    }
    catch (...)
    {
        return false;
    }
    g_autoClose = on;
    return true;
}

// Shared server file: /config/nxremoteplay/server.txt is the ONE source of truth for the server that the
// sysmodule AND this NRO use. The NRO is the only writer; the sysmodule re-reads the file every cycle and applies it,
// and the NRO applies the same file to its own connections (RendezvousClient::LoadServerConfig). Parsing and
// validation are the identical server_config.h in both programs (checked by Tools/Test-Compatibility.py).
static bool LoadServerConfigFile(ServerConfig &cfg)
{
    ServerCfg_Defaults(&cfg);
    try
    {
        const std::string path = std::string(SDMC) + SERVERCFG_PATH;
        if (!fs::Exists(path))
            return false;
        auto bytes = fs::OpenFile(path);
        std::string text(bytes.begin(), bytes.end());
        return ServerCfg_Parse(text.c_str(), &cfg);
    }
    catch (...)
    {
        return false;
    }
}

static bool SaveServerConfigFile(const ServerConfig &cfg)
{
    char buf[256];
    const size_t n = ServerCfg_Format(&cfg, buf, sizeof(buf));
    if (n == 0)
        return false;
    try
    {
        fs::CreateDir(SDMC "/config/nxremoteplay/");
        fs::WriteFile(std::string(SDMC) + SERVERCFG_PATH, std::vector<u8>(buf, buf + n));
        return true;
    }
    catch (...)
    {
        return false;
    }
}

// Validates "host[:port]" (IP or DNS name, kept as typed, port optional -> 7921) into "host:port".
static bool NormalizeServerText(const char *text, std::string &out)
{
    char o[SERVERCFG_TEXT_MAX];
    if (!ServerCfg_Normalize(text, o, sizeof(o)))
        return false;
    out = o;
    return true;
}

// While the NRO is the app in front, the console ignores every viewer's controller, touch and HOME input (all of
// it; the console's own controls still work). Reported once a second; the console stops blocking 3 s after the
// last report, so a closed or suspended NRO never leaves the block on. A console that does not know the command answers
// ERR_IPC_UNKCMD and is not asked again this run.
void ReportNroFront()
{
    static double lastReport = -1000.0;
    static bool unsupported = false;
    const double now = ImGui::GetTime();
    if (unsupported || now - lastReport < 1.0 || appletGetFocusState() != AppletFocusState_InFocus)
        return;
    lastReport = now;
    Result rc;
    if (g_hostingConnected)
        rc = NxRemotePlaySetNroFront(true);
    else
    {
        rc = NxRemotePlayConnect();
        if (R_FAILED(rc))
            return; // NX-Remote-Play is not running: nobody to block
        rc = NxRemotePlaySetNroFront(true);
        NxRemotePlayClose();
    }
    if (R_FAILED(rc) && rc == ERR_IPC_UNKCMD)
        unsupported = true;
}

// ---- what this Switch is hosting, read from the module ----
struct Sala
{
    bool module = false;     // the module answers
    bool wanted = true;      // hosting is on (from the SD card while the module does not answer)
    bool viewersOk = false, trust = false; // the module lists viewers / knows trusted devices
    HostingSnapshot now = {};
    ViewerInfo viewers[VIEWER_INFO_SLOTS] = {};
    double kickedAt[VIEWER_INFO_SLOTS] = {-1000.0, -1000.0, -1000.0};
} g_sala;
bool g_sondearYa = true;

bool SalaEncendida()
{
    return g_sala.module ? g_sala.now.state != HostingState_Disabled : g_sala.wanted;
}
// People can join: with a server, or at least from this network.
bool SalaAbierta()
{
    return g_sala.module && g_sala.now.id[0] &&
           (g_sala.now.state == HostingState_Registered || g_sala.now.state == HostingState_Error);
}
int Jugando()
{
    int count = 0;
    for (const ViewerInfo &viewer : g_sala.viewers)
        count += viewer.present ? 1 : 0;
    return count;
}

// hold: keep one session open and ask four times a second (the pages about the room); otherwise a short session every two
// seconds. One missed answer changes nothing: only the second in a row means that the module is not there.
void SondearSala(bool hold)
{
    static double last = -1000.0;
    static int misses = 0, turn = 0;
    const double now = ImGui::GetTime();
    if (!g_sondearYa && now - last < (hold ? 0.25 : 2.0))
        return;
    const bool all = g_sondearYa || !hold || (++turn & 1);
    g_sondearYa = false;
    last = now;
    if (!g_hostingConnected)
        g_hostingConnected = R_SUCCEEDED(NxRemotePlayConnect());
    HostingSnapshot fresh = {};
    if (g_hostingConnected && R_SUCCEEDED(NxRemotePlayGetHostingState(&fresh)))
    {
        misses = 0;
        g_sala.module = true;
        g_sala.now = fresh;
        if (all)
        {
            ViewerInfo viewers[VIEWER_INFO_SLOTS] = {};
            Result rc = 0;
            for (int slot = 0; slot < VIEWER_INFO_SLOTS && R_SUCCEEDED(rc); ++slot)
                rc = NxRemotePlayGetViewer(slot, &viewers[slot]);
            g_sala.viewersOk = R_SUCCEEDED(rc);
            if (g_sala.viewersOk)
                memcpy(g_sala.viewers, viewers, sizeof(viewers));
            TrustedInfo first;
            g_sala.trust = g_sala.viewersOk && R_SUCCEEDED(NxRemotePlayGetTrusted(0, &first)); // an older module: ERR_IPC_UNKCMD
        }
    }
    else if (++misses >= 2 || !g_hostingConnected)
    {
        g_sala.module = false;
        g_sala.viewersOk = g_sala.trust = false;
        memset(g_sala.viewers, 0, sizeof(g_sala.viewers));
        g_sala.wanted = ReadPersistedHostingEnabledFromSd();
        if (g_hostingConnected)
            NxRemotePlayClose();
        g_hostingConnected = false;
    }
    if (!hold && g_hostingConnected)
    {
        NxRemotePlayClose();
        g_hostingConnected = false;
    }
}

// Hosting on or off is a setting: through the module when it answers, on the SD card (read at its next start) when not.
void EncenderSala(bool on)
{
    static double last = -1000.0;
    if (ImGui::GetTime() - last < 0.3)
        return;
    last = ImGui::GetTime();
    if (g_sala.module && g_hostingConnected)
        NxRemotePlaySetHostingEnabled(on);
    else
        WritePersistedHostingEnabledToSd(on);
    g_sala.wanted = on;
    g_sondearYa = true;
}

// ---- moving between pages ----
Page g_desde = Page::Home; // where Settings and Trusted go back to
int g_focoVida = 0;
void Ir(Page page, const char *focus)
{
    if (page == Page::Settings || page == Page::Trusted)
        g_desde = currentPage == Page::Host ? Page::Host : Page::Home;
    if (page == Page::Settings)
    {
        serverPageFresh = true;
        RefreshSystemPatchStatus();
    }
    if (page != currentPage)
        g_sondearYa = true;
    currentPage = page;
    PedirFoco = focus;
    g_focoVida = 2;
}
int g_puesto = 0; // the player shown by Page::Viewers
void Volver()
{
    switch (currentPage)
    {
    case Page::Settings:
    case Page::Trusted:
        if (g_desde == Page::Host)
            Ir(Page::Host, currentPage == Page::Settings ? "sajustes" : "sconfianza");
        else
            Ir(Page::Home, currentPage == Page::Settings ? "hajustes" : "hconfianza");
        break;
    case Page::Viewers:
        Ir(Page::Host, (std::string("puesto") + std::to_string(g_puesto)).c_str());
        break;
    case Page::Host:
        Ir(Page::Home, "compartir");
        break;
    case Page::ConnectorPlayback:
        Ir(Page::Connect, "entrar"); // scenes::Host ends the connection
        break;
    default:
        // Leaving while it is still connecting gives up on it: nobody would see that room open.
        if (Network::Rendezvous::Connector::GetState() != Network::Rendezvous::State::Idle)
            Network::Rendezvous::Connector::Disconnect();
        Ir(Page::Home, "jugar");
        break;
    }
}

// The server's announcements between left and right: centred and still when they fit, otherwise scrolling right to left. Colour
// marks ({red}...{/}) colour parts of the text.
void Anuncio(float left, float right, float y)
{
    constexpr float size = 17;
    const std::string text = Network::Announcements::Text();
    if (text.empty() || right - left < 8 * size)
        return;
    const auto parts = Network::Announcements::Segments(text);
    float width = 0;
    for (const auto &part : parts)
        width += Ancho(part.text, size);
    const auto drawAt = [&](float x) {
        for (const auto &part : parts)
        {
            Letrero(part.text, x, y, size, part.rgb < 0 ? Dorado : Hex((unsigned)part.rgb));
            x += Ancho(part.text, size);
        }
    };
    if (width <= right - left)
        return drawAt(left + (right - left - width) / 2);
    const float period = width + 4 * size, offset = std::fmod((float)ImGui::GetTime() * size * 3, period);
    Dibujo()->PushClipRect({left, y - 20}, {right, y + 20}, true);
    for (float x = left - offset; x < right; x += period)
        drawAt(x);
    Dibujo()->PopClipRect();
}
void Pie(const char *action)
{
    Network::Announcements::Poll();
    Caja(30, 647, 1220, 1, 0, Blanco);
    // The first page already has the app's name at the top: there this line credits the original project.
    std::string credit = currentPage == Page::Home ? L("Basada en NX Remote Play, de ", "Based on NX Remote Play, by ") : "OQB Remote Play";
    Letrero(credit, 60, 682, 18, Gris);
    if (currentPage == Page::Home)
    {
        Letrero("ElectroTamp", 60 + Ancho(credit, 18), 682, 18);
        credit += "ElectroTamp";
    }
    bool pressed;
    float x = Ayuda("A", action, 1219, pressed);
    if (currentPage != Page::Home)
    {
        x = Ayuda("B", L("Volver", "Back"), x, pressed);
        if (pressed)
            Volver();
        return;
    }
    if (app::HasReturn())
        x = Ayuda("B", L("Volver a OQB Updater", "Back to OQB Updater"), x, pressed);
    else
        x = Ayuda("+", L("Salir", "Exit"), x, pressed);
    if (pressed)
        app::RequestExit();
    Anuncio(60 + Ancho(credit, 18) + 24, x, 682);
}
void CabeceraRed(const char *title)
{
    const bool online = g_sala.module && g_sala.now.state == HostingState_Registered ? true
                        : g_sala.module && g_sala.now.state == HostingState_Error    ? false
                                                                                     : Network::Rendezvous::IsServerReachable();
    Cabecera(title, online ? L("En línea", "Online") : L("Sin servidor", "No server"), online ? Verde : Dorado);
}
void CabeceraSala(const char *title)
{
    if (!g_sala.module)
        Cabecera(title, L("Falta reiniciar", "Restart needed"), Dorado);
    else if (!SalaEncendida())
        Cabecera(title, L("Sala cerrada", "Room closed"), Gris);
    else if (SalaAbierta())
        Cabecera(title, L("Sala abierta", "Room open"), Verde);
    else
        Cabecera(title, g_sala.now.state == HostingState_Error ? L("Sin servidor", "No server") : L("Abriendo sala…", "Opening room…"), Dorado);
}
std::string NombreDe(int slot)
{
    const ViewerInfo &viewer = g_sala.viewers[slot];
    return viewer.name[0] ? std::string(viewer.name) : std::string(L("Jugador ", "Player ")) + std::to_string(slot + 1);
}
std::string DetalleDe(int slot)
{
    const ViewerInfo &viewer = g_sala.viewers[slot];
    const unsigned s = viewer.seconds;
    std::string time = s < 10     ? L("recién entró", "just joined")
                       : s < 60   ? std::to_string(s) + " s"
                       : s < 3600 ? std::to_string(s / 60) + " min"
                                  : std::to_string(s / 3600) + " h " + std::to_string(s % 3600 / 60) + " min";
    return std::string(viewer.kind == ViewerInfoKind_Local ? L("Misma red", "Same network") : "Internet") + "  ·  " + time;
}

// A list longer than its place. Rows keep their names by position on the screen: past the last (or first) one the list moves
// under a focus that stays put. A finger drags it.
struct Lista
{
    int first = 0, focused = -1;
    bool upHeld = false, downHeld = false;
    float carry = 0;

    void Mover(int count, int visible, float step, ImVec2 min, ImVec2 max, const std::string &name)
    {
        first = std::max(0, std::min(first, count - visible));
        const float stick = g_gamepad.axes[GLFW_GAMEPAD_AXIS_LEFT_Y];
        const bool up = g_gamepad.buttons[GLFW_GAMEPAD_BUTTON_DPAD_UP] || stick < -0.5f;
        const bool down = g_gamepad.buttons[GLFW_GAMEPAD_BUTTON_DPAD_DOWN] || stick > 0.5f;
        if (down && !downHeld && focused == visible - 1 && first + visible < count)
        {
            ++first;
            PedirFoco = name + std::to_string(visible - 1);
            g_focoVida = 2;
        }
        if (up && !upHeld && focused == 0 && first > 0)
        {
            --first;
            PedirFoco = name + "0";
            g_focoVida = 2;
        }
        upHeld = up;
        downHeld = down;
        if (ImGui::IsMouseDown(0) && ImGui::IsMouseHoveringRect(min, max, false))
        {
            carry += ImGui::GetIO().MouseDelta.y;
            for (; carry <= -step && first + visible < count; carry += step)
                ++first;
            for (; carry >= step && first > 0; carry -= step)
                --first;
        }
        else
            carry = 0;
        focused = -1;
    }
};

// ---- Juego remoto: the first page ----
void RenderHome()
{
    CabeceraSala("OQB REMOTE PLAY");
    const struct
    {
        const char *name, *picture, *title, *first, *second;
        Page page;
        const char *focus;
        ImVec2 at;
    } cards[] = {
        {"jugar", "consola_juego", L("JUGAR OTRA SWITCH", "PLAY ANOTHER SWITCH"), L("Entra con el ID y la clave de la otra", "Join with the other console's ID and"),
         L("consola y juégala desde esta.", "password, and play it from this one."), Page::Connect, connectSessionId[0] && connectPassword[0] ? "entrar" : "id", {138, 150}},
        {"compartir", "consola_g", L("COMPARTIR ESTA", "SHARE THIS ONE"), L("Abre la sala y hasta tres amigos", "Open the room and up to three friends"),
         L("juegan contigo desde donde estén.", "play with you from wherever they are."), Page::Host, "sala", {138, 150}},
    };
    for (int i = 0; i < 2; ++i)
    {
        const auto &card = cards[i];
        const float x = 56 + i * 592.f;
        const Zona zone = Tocar(card.name, x, 92, 576, 420);
        Ficha(x, 92, 576, 420, x + 390, 220, 250);
        if (zone.hot)
            Caja(x, 92, 576, 420, 20, Hex(0xFFFFFF, .03f));
        Foto(card.picture, x + card.at.x, card.at.y);
        Letrero(card.title, x + 34, 392, 58, Blanco, 0, Letra::Titulo, 1);
        Letrero(card.first, x + 34, 440, 19);
        Letrero(card.second, x + 34, 467, 19);
        if (zone.ring)
            Foco(x, 92, 576, 420, 20);
        if (zone.pressed)
            Ir(card.page, card.focus);
    }

    std::string who;
    for (int slot = 0; slot < VIEWER_INFO_SLOTS; ++slot)
        if (g_sala.viewers[slot].present)
            who += (who.empty() ? "" : ", ") + NombreDe(slot);
    const bool update = Network::UpdateCheck::Current() == Network::UpdateCheck::State::Available;
    const struct
    {
        const char *name, *title;
        std::string detail;
    } small[] = {
        {"hquien", L("Quiénes juegan", "Who's playing"), who.empty() ? L("Nadie por ahora", "Nobody right now") : who},
        {"hconfianza", L("Equipos de confianza", "Trusted devices"), L("Siempre pueden jugar", "They can always play")},
        {"hajustes", L("Ajustes", "Settings"), update ? L("Hay una versión nueva", "There's a new version") : L("Tu nombre, servidor y versión", "Your name, server and version")},
    };
    for (int i = 0; i < 3; ++i)
    {
        const float x = 56 + i * 394.6f;
        const Zona zone = Tocar(small[i].name, x, 530, 378, 92);
        Tarjeta(x, 530, 378, 92);
        if (zone.hot)
            Caja(x, 530, 378, 92, 16, Hex(0xFFFFFF, .05f));
        Letrero(small[i].title, x + 24, 562, 20);
        Linea(small[i].detail, x + 24, 591, 15.5f, 330, i == 2 && update ? Lima : Gris);
        if (zone.ring)
            Foco(x, 530, 378, 92);
        if (zone.pressed)
            i == 0 ? Ir(Page::Host, "sala") : i == 1 ? Ir(Page::Trusted, "equipo0") : Ir(Page::Settings, update ? "fila5" : "fila0");
    }
    Pie(L("Abrir", "Open"));
}

// ---- Jugar otra Switch ----
// The system keyboard for one of the two codes: only letters and digits, in capitals.
bool EscribirCodigo(const char *header, char (&code)[6])
{
    std::string text = code;
    if (!EditTextWithKeyboard(header, L("Cinco letras o números", "Five letters or digits"), text, 5))
        return false;
    size_t n = 0;
    for (char c : text)
        if (std::isalnum((unsigned char)c) && n < 5)
            code[n++] = (char)std::toupper((unsigned char)c);
    std::memset(code + n, 0, sizeof(code) - n);
    return true;
}
void Entrar(const std::string &id, const std::string &password)
{
    std::snprintf(connectSessionId, sizeof(connectSessionId), "%s", id.c_str());
    std::snprintf(connectPassword, sizeof(connectPassword), "%s", password.c_str());
    WriteLastJoinToSd();
    if (Network::Rendezvous::Connector::GetState() != Network::Rendezvous::State::Idle)
        Network::Rendezvous::Connector::Disconnect(); // a try that failed, or one to another console
    Network::Rendezvous::Connector::SetViewerName(EffectiveViewerName());
    Network::Rendezvous::Connector::Connect(connectSessionId, connectPassword);
}
void GuardarConsola()
{
    // Saving an ID that is already saved updates its name and password; an empty name shows the ID.
    auto existing = std::find_if(g_favorites.begin(), g_favorites.end(), [](const Favorite &fav) { return fav.id == connectSessionId; });
    std::string name = existing != g_favorites.end() && existing->name != existing->id ? existing->name : "";
    if (!EditTextWithKeyboard(L("Nombre para esta consola", "Name for this console"), L("Vacío: se usa el ID", "Empty: the ID is used"), name, ViewerName::MaxChars))
        return;
    name = ViewerName::Clean(name);
    Favorite fav{connectSessionId, connectPassword, name.empty() ? std::string(connectSessionId) : name};
    if (existing != g_favorites.end())
        *existing = fav;
    else
        g_favorites.push_back(fav);
    SaveFavorites();
}
void RenderConnect()
{
    using Network::Rendezvous::State;
    namespace Connector = Network::Rendezvous::Connector;

    // Register the media callbacks before starting the connector.
    ConnectorMedia::EnsureVideoCallbackRegistered();
    ConnectorMedia::EnsureStillFrameCallbackRegistered();
    const State state = Connector::GetState();
    if (state == State::Connected)
    {
        currentPage = Page::ConnectorPlayback;
        return;
    }
    const bool joining = state == State::Requesting || state == State::Paired || state == State::Handshaking;

    CabeceraRed(L("JUGAR OTRA SWITCH", "PLAY ANOTHER SWITCH"));
    Ficha(56, 92, 716, 530, 560, 190, 240);
    Foto("consola_sala", 470, 112);
    Letrero(L("ENTRA A OTRA SALA", "JOIN ANOTHER ROOM"), 90, 144, 56, Blanco, 0, Letra::Titulo, 1);
    Letrero(L("Escribe el ID y la clave que", "Enter the ID and password"), 90, 188, 18);
    Letrero(L("salen en la otra consola.", "shown on the other console."), 90, 213, 18);

    const char *idHeader = L("ID de la otra Switch", "The other Switch's ID"), *keyHeader = L("Clave de la otra Switch", "The other Switch's password");
    const Zona id = Tocar("id", 82, 308, 300, 84), key = Tocar("clave", 416, 308, 300, 84);
    Codigo("ID", connectSessionId, 90, 300, true, true);
    Codigo(L("CLAVE", "PASSWORD"), connectPassword, 424, 300, true, true);
    if (id.ring)
        Foco(82, 308, 300, 84);
    if (key.ring)
        Foco(416, 308, 300, 84);
    const auto focus = [](const char *name) {
        PedirFoco = name;
        g_focoVida = 2;
    };
    const auto next = [&] { focus(std::strlen(connectSessionId) < 5 ? "id" : std::strlen(connectPassword) < 5 ? "clave" : "entrar"); };
    if (id.pressed && !joining && EscribirCodigo(idHeader, connectSessionId))
        next();
    if (key.pressed && !joining && EscribirCodigo(keyHeader, connectPassword))
        next();

    if (joining)
    {
        const std::string step = Tr(Connector::GetStatusText());
        Girando(102, 440, 11);
        Linea(step.empty() ? L("Conectando…", "Connecting…") : step, 126, 440, 17, 600);
    }
    else if (state == State::Error)
        Parrafo(Tr(Connector::GetErrorMessage()), 90, 428, 16, 640, Rojo);
    else
        Linea(L("Toca las casillas para escribir. No hace falta usar mayúsculas.", "Tap the boxes to type. Capitals are not needed."), 90, 440, 16, 640, Gris);

    // One name for both, so the focus stays on the button while it changes.
    if (Boton("entrar", joining ? L("Cancelar", "Cancel") : L("Entrar", "Join"), 250, 520, 320, joining ? Tono::Peligro : Tono::Lleno))
    {
        if (joining)
            Connector::Disconnect();
        else if (std::strlen(connectSessionId) < 5)
        {
            if (EscribirCodigo(idHeader, connectSessionId))
                next();
        }
        else if (std::strlen(connectPassword) < 5)
        {
            if (EscribirCodigo(keyHeader, connectPassword))
                next();
        }
        else
            Entrar(connectSessionId, connectPassword);
    }
    const bool complete = std::strlen(connectSessionId) == 5 && std::strlen(connectPassword) == 5;
    if (Boton("guardar", L("Guardar", "Save"), 562, 520, 260, Tono::Borde, complete && !joining))
        GuardarConsola();

    // Saved consoles. The x asks once more before it removes one.
    static Lista list;
    static std::string removing;
    static double removingUntil = 0;
    const int count = (int)g_favorites.size(), visible = count > 3 ? 4 : 3;
    list.Mover(count, visible, 112, {796, 142}, {1224, 142 + visible * 112.f}, "guardada");
    Letrero(L("GUARDADAS", "SAVED"), 812, 112, 28, Blanco, 0, Letra::Pixel);
    if (count > visible)
        Letrero(std::to_string(list.first + 1) + "-" + std::to_string(list.first + visible) + L(" de ", " of ") + std::to_string(count), 1216, 112, 15, Gris, 2);
    int remove = -1, join = -1;
    for (int row = 0; row < visible && list.first + row < count; ++row)
    {
        const Favorite &fav = g_favorites[list.first + row];
        const float y = 142 + row * 112.f;
        const std::string number = std::to_string(row);
        const Zona main = Tocar(("guardada" + number).c_str(), 796, y, 372, 98), cross = Tocar(("quitar" + number).c_str(), 1168, y + 24, 50, 50);
        const bool sure = removing == fav.id && ImGui::GetTime() < removingUntil;
        Tarjeta(796, y, 428, 98);
        if (main.hot)
            Caja(796, y, 372, 98, 16, Hex(0xFFFFFF, .05f));
        Foto("ic_switch", 810, y + 13);
        Linea(fav.name, 902, y + 37, 21, 178);
        Letrero("ID " + fav.id, 902, y + 64, 15, Gris);
        Letrero(sure ? L("¿Quitar?", "Remove?") : L("Entrar", "Join"), 1156, y + 50, 17, sure ? Rojo : Lima, 2);
        if (cross.hot || sure)
            Punto(1193, y + 49, 20, Hex(0xF09595, sure ? .3f : .18f));
        Equis(1193, y + 49, 6, sure || cross.hot ? Rojo : Gris);
        if (main.ring)
            Foco(796, y, 372, 98);
        if (cross.ring)
            Foco(1170, y + 26, 46, 46, 23);
        if (main.ring || cross.ring)
            list.focused = row;
        if (main.pressed && !joining)
            join = list.first + row;
        if (cross.pressed)
        {
            if (sure)
                remove = list.first + row;
            removing = fav.id;
            removingUntil = ImGui::GetTime() + 4;
        }
    }
    if (count < visible)
    {
        const float y = 142 + count * 112.f;
        Caja(796, y, 428, 144, 16, Hex(0x050407, .62f), Hex(0xFFFFFF, .1f));
        Letrero(L("Guarda una consola", "Save a console"), 820, y + 36, 19);
        Parrafo(L("La próxima vez entras con un toque, mientras no cambie su código.", "Next time you join with one tap, as long as its code stays the same."), 820, y + 67, 15.5f, 380, Gris);
    }
    if (join >= 0)
    {
        const Favorite fav = g_favorites[join];
        Entrar(fav.id, fav.password);
        focus("entrar");
    }
    if (remove >= 0)
    {
        g_favorites.erase(g_favorites.begin() + remove);
        SaveFavorites();
        removing.clear();
        focus("entrar");
    }
    Pie(id.ring || key.ring ? L("Escribir", "Type") : L("Elegir", "Select"));
}

// ---- Compartir esta Switch ----
void RenderHost()
{
    const bool on = SalaEncendida(), open = SalaAbierta(), broken = !g_sala.module,
               failed = !broken && g_sala.now.state == HostingState_Error && !open;
    CabeceraSala(L("COMPARTIR ESTA SWITCH", "SHARE THIS SWITCH"));
    Ficha(56, 92, 1168, 250, 960, 190, 260, open);
    Foto(open ? "consola" : "consola_apagada", 830, 112);
    if (open)
        for (int slot = 0; slot < VIEWER_INFO_SLOTS; ++slot)
            if (g_sala.viewers[slot].present)
                Foto("consola_" + std::to_string(slot + 1), 830, 112);

    const char *title = broken   ? L("FALTA REINICIAR", "RESTART NEEDED")
                        : !on    ? L("SALA CERRADA", "ROOM CLOSED")
                        : open   ? L("SALA ABIERTA", "ROOM OPEN")
                        : failed ? L("NO SE PUDO ABRIR", "COULD NOT OPEN")
                                 : L("ABRIENDO SALA", "OPENING ROOM");
    const char *detail = broken   ? L("OQB Remote Play no está encendido. Reinicia la consola para usarlo.", "OQB Remote Play isn't running. Restart the console to use it.")
                         : !on    ? L("Nadie puede entrar. Ábrela y te damos un código.", "Nobody can join. Open it and you get a code.")
                         : open   ? L("En el otro equipo, abre OQB Remote Play y escribe:", "On the other device, open OQB Remote Play and enter:")
                         : failed ? L("Lo intentamos de nuevo solos.", "We keep trying by ourselves.")
                                  : L("Un momento, estamos pidiendo tu código.", "One moment, we're asking for your code.");
    Letrero(title, 90, 136, 56, Blanco, 0, Letra::Titulo, 1);
    Linea(detail, 90, 176, 18, 720);
    Codigo("ID", open ? g_sala.now.id : "", 90, 206, false, open);
    Codigo(L("CLAVE", "PASSWORD"), open ? g_sala.now.password : "", 400, 206, false, open);

    std::string note = L("El código aparece aquí al abrir la sala.", "The code shows up here when you open the room.");
    ImU32 noteColor = Gris;
    if (g_sala.module && g_sala.now.notice[0] && g_sala.now.noticeAgeSec < 30)
        note = Tr(g_sala.now.notice), noteColor = Verde;
    else if (open && g_sala.now.state == HostingState_Error)
        note = L("No hay servidor: por ahora el código solo sirve en tu red.", "No server: for now the code only works on your network."), noteColor = Dorado;
    else if (open)
        note = AutoClose() ? L("Quien tenga el código controla tu consola. Tras 5 minutos sin nadie, se cierra sola.", "Whoever has the code controls your console. It closes after 5 minutes with nobody in.")
                           : L("Quien tenga el código controla tu consola. Queda abierta hasta que la cierres.", "Whoever has the code controls your console. It stays open until you close it."),
        noteColor = Dorado;
    else if (failed)
        note = Tr(g_sala.now.errorMessage), noteColor = Rojo;
    Linea(note, 90, 316, 16, 720, noteColor);

    if (on && !broken && !open && !failed)
        Girando(706, 252, 20);
    if (Boton("sala", on ? L("Cerrar sala", "Close room") : L("Abrir sala", "Open room"), 1010, 304, 250, on ? Tono::Borde : Tono::Lleno))
        EncenderSala(!on);

    for (int slot = 0; slot < VIEWER_INFO_SLOTS; ++slot)
    {
        const float x = 56 + slot * 394.6f;
        const bool taken = open && g_sala.viewers[slot].present;
        const unsigned color = Jugador[slot];
        Zona zone{};
        if (taken)
            zone = Tocar(("puesto" + std::to_string(slot)).c_str(), x, 402, 378, 146);
        Tarjeta(x, 402, 378, 146);
        if (taken)
            Caja(x, 402, 378, 146, 16, Hex(color, zone.hot ? .16f : .08f), Hex(color, .7f), 1.5f);
        Foto(taken ? "control_" + std::to_string(slot + 1) : "control_libre", x + 205, 349);
        Letrero(L("J", "P") + std::to_string(slot + 1), x + 24, 440, 40, taken ? Hex(color) : Hex(0xA3A3A3, .55f), 0, Letra::Pixel);
        const bool leaving = taken && ImGui::GetTime() - g_sala.kickedAt[slot] < 4;
        Linea(taken ? NombreDe(slot) : open ? L("Libre", "Free") : L("Vacío", "Empty"), x + 24, 490, 20, 330, taken ? Blanco : Gris);
        Linea(leaving ? L("Saliendo…", "Leaving…") : taken ? DetalleDe(slot) : open ? L("Esperando jugador", "Waiting for a player") : L("Abre la sala para jugar", "Open the room to play"),
              x + 24, 519, 16, 330, leaving ? Dorado : Gris);
        if (zone.ring)
            Foco(x, 402, 378, 146);
        if (zone.pressed && !leaving)
        {
            g_puesto = slot;
            Ir(Page::Viewers, "pcontroles");
        }
    }

    const struct
    {
        const char *name, *label;
        bool enabled;
    } buttons[] = {{"scodigo", L("Código nuevo", "New code"), open}, {"sconfianza", L("Equipos de confianza", "Trusted devices"), true}, {"sajustes", L("Ajustes", "Settings"), true}};
    for (int i = 0; i < 3; ++i)
    {
        const float x = 56 + i * 394.6f;
        const Zona zone = Tocar(buttons[i].name, x, 566, 378, 56);
        Tarjeta(x, 566, 378, 56, 14);
        if (zone.hot && buttons[i].enabled)
            Caja(x, 566, 378, 56, 14, Hex(0xFFFFFF, .05f));
        Letrero(buttons[i].label, x + 189, 594, 18, buttons[i].enabled ? Blanco : Gris, 1);
        if (zone.ring)
            Foco(x, 566, 378, 56, 14);
        if (!zone.pressed || !buttons[i].enabled)
            continue;
        if (i == 0)
        {
            NxRemotePlayRequestNewCode();
            g_sondearYa = true;
        }
        else
            i == 1 ? Ir(Page::Trusted, "equipo0") : Ir(Page::Settings, "fila0");
    }
    Pie(L("Elegir", "Select"));
}

// ---- Quién juega: one player ----
void RenderViewers()
{
    ViewerInfo &viewer = g_sala.viewers[g_puesto];
    if (!viewer.present)
        return Ir(Page::Host, "sala"); // they left
    // An older module reports no permissions; only a device that proved its key can be trusted, and a trusted one is never blocked.
    const bool permissions = viewer.flags & VIEWER_FLAG_SUPPORTED, canTrust = viewer.flags & VIEWER_FLAG_HAS_KEY,
               trusted = viewer.flags & VIEWER_FLAG_TRUSTED;
    const std::string number = std::to_string(g_puesto + 1);
    Cabecera(L("QUIÉN JUEGA", "WHO'S PLAYING"), std::to_string(Jugando()) + L(" de 3 puestos", " of 3 places"), Celeste);
    Ficha(56, 92, 460, 530, 286, 230, 230);
    Foto("control_" + number + "g", 126, 120);
    Letrero(L("J", "P") + number, 90, 398, 62, Hex(Jugador[g_puesto]), 0, Letra::Pixel);
    Linea(NombreDe(g_puesto), 90, 452, 26, 392);
    Linea(DetalleDe(g_puesto), 90, 486, 17, 392, Gris);
    if (trusted)
        Pildora(90, 536, L("De confianza", "Trusted"), 0x9DEA9A);

    const char *always = L("Siempre puede: es de confianza", "Always allowed: it's trusted"), *old = L("El módulo de la Switch es antiguo", "The Switch's module is an old one");
    const auto permission = [&](const char *name, const char *title, const char *detail, float y, u32 flag) {
        const bool on = trusted || !(viewer.flags & flag), usable = permissions && !trusted;
        const Zona zone = Fila(name, title, trusted ? always : permissions ? detail : old, 536, y, 688, 98, 540, usable ? Blanco : Gris);
        Interruptor(1130, y + 33, on, usable ? 1 : .4f);
        if (!zone.pressed || !usable)
            return;
        const u32 flags = (viewer.flags & (VIEWER_FLAG_NO_CONTROLS | VIEWER_FLAG_NO_HOME)) ^ flag;
        if (R_SUCCEEDED(NxRemotePlaySetViewerPermissions(g_puesto, flags)))
            viewer.flags = (uint8_t)((viewer.flags & ~(VIEWER_FLAG_NO_CONTROLS | VIEWER_FLAG_NO_HOME)) | flags);
    };
    permission("pcontroles", L("Controles", "Controls"), L("Puede jugar con sus botones", "Can play with its buttons"), 92, VIEWER_FLAG_NO_CONTROLS);
    permission("phome", L("Botón HOME", "HOME button"), L("Puede ir al menú de tu consola", "Can go to your console's menu"), 204, VIEWER_FLAG_NO_HOME);
    const Zona trust = Fila("pconfianza", L("De confianza", "Trusted"), canTrust ? L("Lo recordamos y nunca se bloquea", "Remembered, and never blocked") : L("Su app no lo permite", "Its app doesn't support this"),
                            536, 316, 688, 98, 540, canTrust ? Blanco : Gris);
    Interruptor(1130, 349, trusted, canTrust ? 1 : .4f);
    if (trust.pressed && canTrust && R_SUCCEEDED(NxRemotePlaySetViewerTrusted(g_puesto, !trusted)))
        viewer.flags ^= VIEWER_FLAG_TRUSTED;
    const Zona kick = Fila("psacar", L("Sacar de la sala", "Remove from the room"), L("No puede volver durante un minuto", "Can't come back for a minute"), 536, 428, 688, 98, 620, Rojo);
    Letrero(L("Los cambios se guardan al momento.", "Changes are saved right away."), 536, 574, 16, Gris);
    Pie(kick.ring ? L("Sacar", "Remove") : L("Cambiar", "Change"));
    if (kick.pressed && R_SUCCEEDED(NxRemotePlayKickViewer(g_puesto)))
    {
        g_sala.kickedAt[g_puesto] = ImGui::GetTime();
        Ir(Page::Host, "sala");
    }
}

// ---- Equipos de confianza: every one the console remembers, connected or not ----
void RenderTrusted()
{
    static TrustedInfo devices[16] = {};
    static int count = 0;
    static bool ok = false;
    static double last = -1000.0;
    static Lista list;
    static std::string removing;
    static double removingUntil = 0;
    const double now = ImGui::GetTime();
    static int lastFrame = 0;
    if (ImGui::GetFrameCount() != lastFrame + 1)
        last = -1000.0; // the page was just opened: read the list right away
    lastFrame = ImGui::GetFrameCount();
    if (now - last >= 1 && g_hostingConnected)
    {
        last = now;
        TrustedInfo fresh[16] = {};
        Result rc = 0;
        int n = 0;
        for (; n < 16; ++n)
            if (R_FAILED(rc = NxRemotePlayGetTrusted(n, &fresh[n])) || !fresh[n].present)
                break;
        ok = R_SUCCEEDED(rc);
        if (ok)
        {
            memcpy(devices, fresh, sizeof(devices));
            count = n;
        }
    }

    CabeceraSala(L("EQUIPOS DE CONFIANZA", "TRUSTED DEVICES"));
    Ficha(56, 92, 460, 530, 286, 230, 230);
    Foto("control_1g", 126, 120);
    Letrero(L("SIEMPRE PUEDEN JUGAR", "THEY CAN ALWAYS PLAY"), 90, 398, 46, Blanco, 0, Letra::Titulo, 1);
    Parrafo(L("Sus botones y HOME siempre funcionan, aunque tengas esta app abierta.", "Their buttons and HOME always work, even while this app is open."), 90, 442, 17, 392);
    Parrafo(L("Para agregar uno, entra a su puesto en la sala y enciende De confianza.", "To add one, open its place in the room and turn on Trusted."), 90, 516, 16, 392, Gris);

    constexpr int visible = 5;
    if (!g_sala.module || !ok || count == 0)
    {
        Tarjeta(536, 92, 688, 98);
        const char *note = !g_sala.module            ? L("OQB Remote Play no está encendido", "OQB Remote Play isn't running")
                           : ok                      ? L("Todavía no hay ninguno", "None yet")
                           : g_sala.trust            ? L("Buscando…", "Reading…")
                                                     : L("El módulo de la Switch es antiguo", "The Switch's module is an old one");
        Letrero(note, 564, 129, 21, Gris);
        Letrero(!g_sala.module ? L("Reinicia la consola para usarlo.", "Restart the console to use it.") : ok ? L("Los que agregues salen aquí.", "The ones you add show up here.") : "", 564, 157, 16, Gris);
    }
    else
    {
        list.Mover(count, visible, 108, {536, 92}, {1224, 622}, "equipo");
        for (int row = 0; row < visible && list.first + row < count; ++row)
        {
            const TrustedInfo &device = devices[list.first + row];
            const float y = 92 + row * 108.f;
            const bool sure = removing == device.key && now < removingUntil;
            // The last digits of its key tell two devices with the same name apart.
            const Zona zone = Fila(("equipo" + std::to_string(row)).c_str(), device.name[0] ? device.name : L("Sin nombre", "No name"),
                                   std::string(L("Su clave termina en ", "Its key ends in ")) + (device.key + 28), 536, y, 688, 98, 480);
            Letrero(sure ? L("¿Quitar?", "Remove?") : L("Quitar", "Remove"), 1196, y + 50, 17, sure ? Rojo : Gris, 2);
            if (zone.ring)
                list.focused = row;
            if (!zone.pressed)
                continue;
            if (sure && R_SUCCEEDED(NxRemotePlayForgetTrusted(device.key)))
            {
                last = -1000.0;
                removing.clear();
                continue;
            }
            removing = device.key;
            removingUntil = now + 4;
        }
        if (count > visible)
            Letrero(std::to_string(list.first + 1) + "-" + std::to_string(list.first + visible) + L(" de ", " of ") + std::to_string(count), 90, 596, 15, Gris);
    }
    Pie(count > 0 ? L("Quitar", "Remove") : L("Elegir", "Select"));
}

// ---- Ajustes: six subjects on the left, the chosen one on the right ----
int g_tema = 0;
void Titulo(const char *title, const char *first, const char *second, const char *picture, float px, float py)
{
    Foto(picture, px, py);
    Letrero(title, 630, 144, 56, Blanco, 0, Letra::Titulo, 1);
    Letrero(first, 630, 188, 18);
    Letrero(second, 630, 214, 18);
}
// QR code of UpdateCheck::OriginalPage (level L): one number per row, its first square in the highest of the 29 bits.
constexpr u32 QrOriginal[] = {
    0x1FC9E67F, 0x10536141, 0x175F495D, 0x174E665D, 0x1750705D, 0x105A2741, 0x1FD5557F, 0x00195900,
    0x1A64C276, 0x1096FD49, 0x17CC9E9E, 0x19A0F216, 0x1D51B9CB, 0x130F1180, 0x0EF5517F, 0x1225EDCA,
    0x1C677122, 0x0CB875E9, 0x127910B3, 0x07B249B3, 0x10D373F4, 0x001AFB17, 0x1FD8D552, 0x104CD51C,
    0x1742B9F2, 0x1755937E, 0x17425B1D, 0x105AAF92, 0x1FD119FA,
};
void CodigoOriginal(float x, float y)
{
    constexpr int squares = std::size(QrOriginal), side = 4, margin = 12;
    Caja(x, y, squares * side + 2 * margin, squares * side + 2 * margin, 10, Blanco);
    for (int row = 0; row < squares; ++row)
        for (int column = 0; column < squares; ++column)
            if (QrOriginal[row] >> (squares - 1 - column) & 1)
                Caja(x + margin + column * side, y + margin + row * side, side, side, 0, Hex(0x08060B));
}
Zona Campo(const char *name, const std::string &title, const std::string &value, float y, ImU32 color)
{
    const Zona zone = Tocar(name, 614, y, 592, 82);
    Caja(614, y, 592, 82, 16, Hex(0x050407, .62f), Hex(0xFFFFFF, zone.hot ? .3f : .1f));
    Linea(title, 638, y + 30, 20, 460);
    Linea(value, 638, y + 58, 16, 460, color);
    if (zone.ring)
        Foco(614, y, 592, 82);
    return zone;
}
void TemaServidor()
{
    static char shown[64] = "", custom[64] = "";
    static bool useDefault = true;
    static int result = 0; // 1 saved, -1 not valid, -2 not written
    const auto copy = [](char (&to)[64], const char *from) { std::snprintf(to, sizeof(to), "%s", from); };
    if (serverPageFresh)
    {
        // The shared file is the truth: both programs apply it. An install without one starts from what the module uses.
        serverPageFresh = false;
        result = 0;
        ServerConfig cfg;
        const bool haveFile = LoadServerConfigFile(cfg);
        useDefault = cfg.useDefault;
        copy(custom, cfg.customServer);
        copy(shown, cfg.defaultServer);
        if (!haveFile && strchr(g_serverDisplay, ':') && strcasecmp(g_serverDisplay, SERVERCFG_BUILTIN_DEFAULT) != 0)
        {
            useDefault = false;
            copy(custom, g_serverDisplay);
        }
    }
    Titulo(L("SERVIDOR", "SERVER"), L("Presenta a los dos equipos.", "It introduces the two devices."), L("El juego no pasa por él.", "The game doesn't go through it."), "router", 930, 112);
    const Zona toggle = Campo("tservidor", L("Usar el de siempre", "Use the usual one"), shown, 330, useDefault ? Celeste : Gris);
    Interruptor(1120, 355, useDefault);
    if (toggle.pressed)
    {
        useDefault = !useDefault;
        result = 0;
    }
    if (useDefault)
    {
        Linea(L("Cámbialo solo si tú o un amigo tienen uno propio.", "Change it only if you or a friend run your own."), 630, 452, 16, 560, Gris);
        Linea(L("Los dos equipos deben usar el mismo.", "Both devices must use the same one."), 630, 478, 16, 560, Gris);
    }
    else if (Campo("tpropio", L("Tu servidor", "Your server"), custom[0] ? custom : L("Toca para escribir la dirección", "Tap to type the address"), 424, custom[0] ? Celeste : Gris).pressed)
    {
        std::string text = custom;
        if (EditTextWithKeyboard(L("Dirección del servidor", "Server address"), L("Nombre o IP, con :puerto si hace falta", "Name or IP, with :port if needed"), text, 63))
        {
            copy(custom, text.c_str());
            result = 0;
        }
    }
    if (Boton("tguardar", L("Guardar", "Save"), 910, 552, 300))
    {
        ServerConfig cfg;
        LoadServerConfigFile(cfg); // keeps the file's "default=" line
        std::string own;
        const bool valid = NormalizeServerText(custom, own);
        if (valid)
            std::snprintf(cfg.customServer, sizeof(cfg.customServer), "%s", own.c_str());
        result = !useDefault && !valid ? -1 : -2;
        cfg.useDefault = useDefault;
        if (result != -1 && SaveServerConfigFile(cfg))
        {
            // The file is the only place it is kept; a running module is told too, so that it changes right now.
            const std::string effective = ServerCfg_Effective(&cfg);
            const bool held = g_hostingConnected;
            if (held || R_SUCCEEDED(NxRemotePlayConnect()))
            {
                char out[64] = {};
                std::snprintf(out, sizeof(out), "%s", effective.c_str());
                NxRemotePlaySetServer(out);
                if (!held)
                    NxRemotePlayClose();
            }
            result = 1;
            if (valid)
                copy(custom, cfg.customServer);
            std::snprintf(g_serverDisplay, sizeof(g_serverDisplay), "%s", effective.c_str());
            // This app's own use of the server (the online mark, joining) follows it at once.
            const auto colon = effective.rfind(':');
            Network::Rendezvous::SetProbeServer(effective.substr(0, colon), (uint16_t)std::atoi(effective.c_str() + colon + 1));
        }
    }
    if (result)
        Linea(result > 0 ? L("Guardado.", "Saved.") : result == -1 ? L("Esa dirección no sirve. Por ejemplo: play.ejemplo.com o 203.0.113.5:7921", "That address isn't valid. For example: play.example.com or 203.0.113.5:7921") : L("No se pudo guardar en la SD.", "Could not save to the SD card."),
              910, 602, 15, 592, result > 0 ? Verde : Rojo, 1);
}
void RenderSettings()
{
    using Update = Network::UpdateCheck::State;
    static bool wasInPanel = false, exported = false, exportedOk = false;
    static std::string exportText;
    const Update update = Network::UpdateCheck::Current();
    const std::string latest = Network::UpdateCheck::Latest();
    CabeceraRed(L("AJUSTES", "SETTINGS"));

    const std::string name = EffectiveViewerName();
    const bool usual = strcasecmp(g_serverDisplay, SERVERCFG_BUILTIN_DEFAULT) == 0;
    const struct
    {
        const char *title;
        std::string detail;
        const char *panel; // the control of the right side that A goes to
    } subjects[] = {
        {L("Tu nombre", "Your name"), name.empty() ? L("Sin nombre", "No name") : name, "tnombre"},
        {L("Cierre automático", "Automatic closing"), AutoClose() ? L("A los 5 minutos sin nadie", "After 5 minutes with nobody in") : L("Apagado", "Off"), "tcierre"},
        {L("Servidor", "Server"), usual ? L("El de siempre", "The usual one") : g_serverDisplay, "tservidor"},
        {L("Parches del sistema", "System patches"), systemPatchFileCount > 0 ? L("Instalados", "Installed") : L("Sin instalar", "Not installed"), ""},
        {L("Registros", "Logs"), L("Para pedir ayuda", "To ask for help"), "tregistro"},
        {L("Más información", "More information"), update == Update::Available ? L("Hay una nueva: ", "New one: ") + latest : Network::UpdateCheck::FullVersion(), "tversion"},
    };
    // Up and down stay on their side; only left and right change sides.
    const bool vertical = GImGui->NavMoveRequest && (GImGui->NavMoveDir == ImGuiDir_Up || GImGui->NavMoveDir == ImGuiDir_Down);
    const bool lockRows = vertical && wasInPanel, lockPanel = vertical && !wasInPanel;
    bool rowFocused = false;
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, lockRows);
    for (int i = 0; i < 6; ++i)
    {
        const float y = 92 + i * 90.f;
        const std::string row = "fila" + std::to_string(i);
        const Zona zone = Fila(row.c_str(), subjects[i].title, subjects[i].detail, 56, y, 520, 80, 430, Blanco, g_tema == i);
        Flecha(550, y + 40, g_tema == i ? Lima : Gris);
        if (zone.ring)
        {
            rowFocused = true;
            if (wasInPanel && g_tema != i)
            {
                // Back from the right side: to the subject that was open, not to the nearest row.
                PedirFoco = "fila" + std::to_string(g_tema);
                g_focoVida = 2;
            }
            else
                g_tema = i;
        }
        if (zone.pressed)
        {
            g_tema = i;
            if (zone.ring)
            {
                PedirFoco = subjects[i].panel;
                g_focoVida = 2;
            }
        }
    }
    ImGui::PopItemFlag();
    wasInPanel = !rowFocused && Mando;
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav, lockPanel);

    Ficha(596, 92, 628, 530, 1080, 200, 230);
    if (g_tema == 0)
    {
        Titulo(L("TU NOMBRE", "YOUR NAME"), L("Así te ven en la otra Switch", "What the other Switch shows"), L("cuando entras a su sala.", "when you join its room."), "control_1", 1010, 130);
        Campo("tcampo", name.empty() ? L("Sin nombre", "No name") : name, g_nickname.empty() ? L("Es el nombre de esta consola", "It's this console's name") : L("Lo elegiste tú", "You chose it"), 330, Celeste);
        Linea(L("Si lo dejas vacío, usamos el nombre de tu consola.", "Leave it empty to use your console's name."), 630, 452, 16, 560, Gris);
        if (Boton("tnombre", L("Cambiar nombre", "Change name"), 910, 552, 300))
            EditNickname();
    }
    else if (g_tema == 1)
    {
        static bool failed = false;
        const bool on = AutoClose();
        Titulo(L("CIERRE", "CLOSING"), L("Para que tu sala no quede", "So that your room isn't"), L("abierta si te olvidas.", "left open by mistake."), "consola_sala", 930, 120);
        const Zona toggle = Campo("tcierre", L("Cerrar la sala sola", "Close the room by itself"),
                                  on ? L("A los 5 minutos sin nadie conectado", "After 5 minutes with nobody in") : L("Apagado: queda abierta hasta que la cierres", "Off: it stays open until you close it"), 330, on ? Celeste : Gris);
        Interruptor(1120, 355, on);
        if (toggle.pressed)
            failed = !SetAutoClose(!on);
        Parrafo(on ? L("Una vez cerrada, nadie puede entrar hasta que la abras otra vez. Si piensas jugar desde lejos más tarde, apágalo.",
                       "Once closed, nobody can join until you open it again. If you plan to play from far away later, turn this off.")
                   : L("Quien tenga el código puede entrar a cualquier hora. Ciérrala tú cuando termines.",
                       "Whoever has the code can join at any time. Close it yourself when you're done."), 630, 452, 16, 560, Gris);
        if (failed)
            Linea(L("No se pudo guardar en la SD.", "Could not save to the SD card."), 910, 602, 15, 592, Rojo, 1);
    }
    else if (g_tema == 2)
        TemaServidor();
    else if (g_tema == 3)
    {
        Titulo(L("PARCHES", "PATCHES"), L("Dejan transmitir los juegos", "They let you stream games"), L("que normalmente no se pueden.", "that normally can't be."), "consola_sala", 930, 120);
        Caja(614, 330, 592, 82, 16, Hex(0x050407, .62f), Hex(0xFFFFFF, .1f));
        Letrero(systemPatchFileCount > 0 ? L("Están instalados", "They are installed") : L("No están instalados", "They are not installed"), 638, 360, 20, systemPatchFileCount > 0 ? Verde : Rojo);
        Linea("/atmosphere/exefs_patches/am/", 638, 388, 16, 540, Celeste);
        Parrafo(L("Vienen con OQB Remote Play y funcionan después de reiniciar. Con unos pocos juegos pueden dar error: para apagarlos, borra los archivos de esa carpeta.",
                  "They come with OQB Remote Play and work after a restart. A few games may crash with them: to turn them off, delete the files in that folder."), 630, 452, 16, 560, Gris);
    }
    else if (g_tema == 4)
    {
        Titulo(L("REGISTROS", "LOGS"), L("Un archivo para que podamos", "One file that helps us"), L("ver qué falló.", "see what went wrong."), "control_libre", 1010, 130);
        Caja(614, 330, 592, 82, 16, Hex(0x050407, .62f), Hex(0xFFFFFF, .1f));
        Linea(!exported ? L("Se guarda en tu SD", "It's saved to your SD card") : exportedOk ? L("Listo, ya está en tu SD", "Done, it's on your SD card") : exportText, 638, 360, 20, 540, !exported ? Blanco : exportedOk ? Verde : Rojo);
        Linea(LogExport::OutputPath, 638, 388, 16, 540, Celeste);
        Parrafo(L("No lleva claves ni códigos de sala, pero sí direcciones de tu red: revísalo antes de publicarlo.",
                  "It holds no passwords or room codes, but it does hold network addresses: look through it before posting it."), 630, 452, 16, 560, Gris);
        if (Boton("tregistro", L("Crear archivo", "Create file"), 910, 552, 300))
        {
            exportedOk = LogExport::Create(exportText);
            exportText = Tr(exportText);
            exported = true;
        }
    }
    else
    {
        const std::string line = update == Update::Available  ? L("Hay una versión nueva: ", "There's a new version: ") + latest
                                 : update == Update::UpToDate ? L("Tienes la más nueva", "You have the newest one")
                                 : update == Update::Failed   ? L("No pudimos revisar. Mira tu internet.", "Could not check. Look at your connection.")
                                 : update == Update::Checking ? L("Buscando…", "Checking…")
                                                              : L("Sin revisar", "Not checked");
        Titulo(L("VERSIÓN", "VERSION"), "OQB Remote Play", Network::UpdateCheck::FullVersion().c_str(), "consola_sala", 930, 112);
        Caja(614, 258, 592, 78, 16, Hex(0x050407, .62f), Hex(0xFFFFFF, .1f));
        Linea(line, 638, 286, 20, 540, update == Update::Available ? Lima : update == Update::UpToDate ? Verde : update == Update::Failed ? Rojo : Blanco);
        Linea(Network::UpdateCheck::ReleasesPage + std::strlen("https://"), 638, 313, 16, 540, Celeste);
        Caja(614, 350, 592, 156, 16, Hex(0x050407, .62f), Hex(0xFFFFFF, .1f));
        Letrero(L("PROYECTO ORIGINAL", "ORIGINAL PROJECT"), 638, 381, 32, Blanco, 0, Letra::Titulo, 1);
        Linea(L("NX Remote Play, de ElectroTamp", "NX Remote Play, by ElectroTamp"), 638, 418, 20, 400);
        Linea(Network::UpdateCheck::OriginalPage + std::strlen("https://"), 638, 447, 16, 400, Celeste);
        Linea(L("Escanea el código para ver su trabajo.", "Scan the code to see their work."), 638, 476, 15, 400, Gris);
        CodigoOriginal(1058, 358);
        if (Boton("tversion", L("Buscar ahora", "Check now"), 910, 552, 300) && update != Update::Checking)
            Network::UpdateCheck::Start();
        Linea(L("Las dos son libres, con licencia GPL-2.0.", "Both are free software, under the GPL-2.0 license."), 910, 602, 15, 592, Gris, 1);
    }
    ImGui::PopItemFlag();
    Pie(L("Elegir", "Select"));
}

// ---- the other Switch's screen ----
constexpr u64 PassthroughComboMask = HidNpadButton_L | HidNpadButton_R | HidNpadButton_ZL | HidNpadButton_ZR;
constexpr double PassthroughComboHoldSeconds = 0.6;
// HOME shortcut (, from the  proposal): hold - and + together to send HOME to the console.
// Works with passthrough on or off; while both are held neither is forwarded to the game.
constexpr u64 HomeComboMask = HidNpadButton_Minus | HidNpadButton_Plus;
constexpr double HomeComboHoldSeconds = 0.5;

// Hoisted to file scope ( bugfix) so scenes::Host's own global
// Cancel/Back handler below can see it - it used to be a plain local static
// inside RenderConnectorPlayback(), which meant B still exited this screen to
// Home the instant it was pressed while passthrough was engaged, because that
// global handler runs BEFORE the per-screen switch and had no way to know
// passthrough was active. Hardware-confirmed real bug  (user: "when
// I push b, in the nro it goes back" during an otherwise-working passthrough
// session) - RenderConnectorPlayback()'s own `if (!passthroughMode &&
// BackButton())` guard further down was correct but never got a chance to
// matter, since currentPage had already been flipped to Home before this
// function's body ran that frame.
static bool passthroughMode = false;

// Controller On/Off (passthrough): turning it on or off from the menu or the L+R+ZL+ZR hold is remembered for the
// next stream and the next launch. Off lets go of held buttons and frees this Switch's player place on a console
// that supports it.
static void SetPassthrough(bool on, const char *how);

// ------------------------------------------------------------------------------------------------
// Stream menu: a draggable, touch-only hamburger circle. Its menu has Home (sends HOME to the console),
// Controller: On/Off (passthrough) and Exit (ends the session, back to Home). It fades to semi-transparent when
// idle, its position is remembered (/config/nxremoteplay/menu_pos.txt), and a GREEN ring means the controller is
// on. The L+R+ZL+ZR hold and the - and + HOME hold are listed in the menu; changes show as a short toast.
// ------------------------------------------------------------------------------------------------
static bool g_streamMenuOpen = false; // file scope: scenes::Host()'s global B handler must not exit while open

namespace
{
constexpr float StreamMenuCircle = 54.0f;
constexpr double StreamMenuFadeDelay = 3.0;
constexpr float StreamMenuIdleAlpha = 0.35f;
const std::string StreamMenuPosPath = std::string(SDMC) + "/config/nxremoteplay/menu_pos.txt";

struct StreamMenuState
{
    float fx = 0.97f, fy = 0.05f; // fractions (0..1) of the free travel area; default near the top-right
    bool loaded = false, dragged = false;
    double lastActive = 0.0, toastUntil = 0.0;
    float alpha = 1.0f;
    std::string toast;
} g_sm;

float Clamp01(float v)
{
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

// Clears any controller-navigation focus / pending activation so no gamepad button can land on (or press)
// anything on the playback screen. The screen has no controller-navigable widgets; touch is unaffected.
void DropNavFocus()
{
    ImGuiContext &g = *GImGui;
    g.NavId = 0;
    g.NavActivateId = g.NavActivateDownId = g.NavActivatePressedId = g.NavInputId = 0;
    g.NavInitRequest = g.NavMoveRequest = false;
    g.NavDisableHighlight = true;
}

void StreamMenuLoadPos()
{
    try
    {
        if (!fs::Exists(StreamMenuPosPath))
            return;
        auto bytes = fs::OpenFile(StreamMenuPosPath);
        std::string s(bytes.begin(), bytes.end());
        float x = 0, y = 0;
        if (sscanf(s.c_str(), "%f %f", &x, &y) == 2)
        {
            g_sm.fx = Clamp01(x);
            g_sm.fy = Clamp01(y);
        }
    }
    catch (...)
    {
    }
}

void StreamMenuSavePos()
{
    try
    {
        fs::CreateDir(SDMC "/config/nxremoteplay/");
        char buf[48];
        const int n = snprintf(buf, sizeof(buf), "%.4f %.4f\n", g_sm.fx, g_sm.fy);
        fs::WriteFile(StreamMenuPosPath, std::vector<u8>(buf, buf + (n > 0 ? n : 0)));
    }
    catch (...)
    {
    }
}

void StreamMenuToast(const std::string &text, double seconds)
{
    g_sm.toast = text;
    g_sm.toastUntil = ImGui::GetTime() + seconds;
}
} // namespace

static void RenderStreamMenu()
{
    auto *draw = ImGui::GetWindowDrawList();
    ImGuiIO &io = ImGui::GetIO();
    const float W = (float)UI::WindowWidth, H = (float)UI::WindowHeight;
    const float S = StreamMenuCircle;
    const double now = ImGui::GetTime();
    if (!g_sm.loaded)
    {
        StreamMenuLoadPos();
        g_sm.loaded = true;
        g_sm.lastActive = now;
    }
    const float maxX = W - S, maxY = H - S;

    //  (user rule): the circle and everything in its menu are TOUCH-ONLY, in every mode. No controller
    // button may focus, highlight, open, close or activate them (they used to be controller-selectable with
    // passthrough off, and a focus left over from that state still let A open the menu once passthrough was on).
    // The circle and the items are always created NoNav, and DropNavFocus() clears any focus that is already set.
    DropNavFocus();

    // ---- the circle (an InvisibleButton: touch/mouse only)
    ImGui::SetCursorPos({g_sm.fx * maxX, g_sm.fy * maxY});
    ImGui::PushItemFlag(ImGuiItemFlags_NoNav | ImGuiItemFlags_NoNavDefaultFocus, true);
    const bool pressed = ImGui::InvisibleButton("streammenu", {S, S});
    ImGui::PopItemFlag();
    const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive(),
               focused = false; // never controller-focused
    const bool deactivated = ImGui::IsItemDeactivated();
    const ImVec2 cmin = ImGui::GetItemRectMin(); // absolute coordinates
    if (ImGui::IsItemActivated())
        g_sm.dragged = false;
    if (active && ImGui::IsMouseDragging(0, 8.0f))
    {
        g_sm.dragged = true;
        g_sm.fx = Clamp01(g_sm.fx + io.MouseDelta.x / maxX);
        g_sm.fy = Clamp01(g_sm.fy + io.MouseDelta.y / maxY);
    }
    if (deactivated && g_sm.dragged)
        StreamMenuSavePos();
    if (pressed && !g_sm.dragged)
        g_streamMenuOpen = !g_streamMenuOpen;
    if (deactivated)
        g_sm.dragged = false;

    // ---- fade: solid while touched/focused/open/just-toasted, semi-transparent otherwise
    if (hovered || active || focused || g_streamMenuOpen || now < g_sm.toastUntil)
        g_sm.lastActive = now;
    float target = 1.0f;
    if (passthroughMode && !(hovered || active || g_streamMenuOpen))
        target = StreamMenuIdleAlpha;
    else if (now - g_sm.lastActive > StreamMenuFadeDelay)
        target = StreamMenuIdleAlpha;
    g_sm.alpha += (target - g_sm.alpha) * std::min(1.0f, io.DeltaTime * 8.0f);
    const float a = g_sm.alpha;

    // Passthrough on keeps the lime ring (the only state indicator on the circle).
    const ImVec2 c = cmin + ImVec2(S / 2, S / 2);
    draw->AddCircleFilled(c, S / 2, Hex(0x08060B, .85f * a), 64);
    draw->AddCircle(c, S / 2, passthroughMode ? Hex(0xD0FF00, a) : Hex(0xFFFFFF, .7f * a), 64, passthroughMode ? 4 : 2);
    for (int i = -1; i <= 1; i++)
        draw->AddLine(c + ImVec2(-12, i * 7.2f), c + ImVec2(12, i * 7.2f), Hex(0xFFFFFF, a), 3);

    // ---- toast next to the circle (passthrough toggled by the combo, etc.)
    if (!g_streamMenuOpen && now < g_sm.toastUntil)
    {
        const float width = Ancho(g_sm.toast, 20) + 36, height = 44;
        const float tx = std::max(18.f, std::min(W - width - 18, c.x - width / 2));
        const float ty = cmin.y + S + 12 + height <= H ? cmin.y + S + 12 : cmin.y - 12 - height;
        Caja(tx, ty, width, height, height / 2, Hex(0x08060B, .85f), Hex(0xFFFFFF, .2f));
        Letrero(g_sm.toast, tx + width / 2, ty + height / 2, 20, passthroughMode ? Lima : Blanco, 1);
    }

    if (!g_streamMenuOpen)
        return;

    // ---- the open menu, wide enough for its longest line
    constexpr float RH = 58, PAD = 12;
    const std::string hints[] = {passthroughMode ? L("Tus botones mueven la otra Switch", "Your buttons control the other Switch")
                                                 : L("Tus botones no llegan a la otra Switch", "Your buttons don't reach the other Switch"),
                                 L("L + R + ZL + ZR: encender o apagar el control", "L + R + ZL + ZR: turn the controller on or off"),
                                 L("- y + a la vez: botón HOME", "- and + together: HOME button")};
    float PW = 380;
    for (const std::string &line : hints)
        PW = std::max(PW, Ancho(line, 17) + 2 * PAD + 32);
    constexpr int rows = 3;
    const float PH = PAD + rows * RH + 102 + PAD;
    const float px = std::max(12.f, std::min(W - PW - 12, c.x - PW / 2));
    const float py = std::max(10.f, cmin.y + S + 10 + PH <= H ? cmin.y + S + 10 : cmin.y - 10 - PH);
    Caja(px, py, PW, PH, 16, Hex(0x15121A, .96f), Hex(0xFFFFFF, .2f), 1.5f);

    // A tap anywhere else (not the panel, not the circle) just closes the menu.
    if (ImGui::IsMouseClicked(0) && !hovered && !ImGui::IsMouseHoveringRect({px, py}, {px + PW, py + PH}, false))
        g_streamMenuOpen = false;

    int row = 0;
    const auto item = [&](const char *id, const char *label, ImU32 color) {
        const float y = py + PAD + row++ * RH;
        const Zona zone = Tocar(id, px + PAD, y, PW - 2 * PAD, RH - 6, false);
        if (zone.hot)
            Caja(px + PAD, y, PW - 2 * PAD, RH - 6, 12, Hex(0xFFFFFF, .10f));
        Letrero(label, px + PAD + 16, y + (RH - 6) / 2, 21, color);
        return zone.pressed;
    };
    const bool home = item("menuhome", L("Botón HOME", "HOME button"), Blanco);
    const bool controller = item("menupass", L("Control", "Controller"), Blanco);
    Interruptor(px + PW - PAD - 76, py + PAD + RH + 10, passthroughMode);
    const bool leave = item("menuexit", L("Salir de la sala", "Leave the room"), Rojo);
    const float line = py + PAD + rows * RH;
    Caja(px + PAD + 4, line + 2, PW - 2 * PAD - 8, 1, 0, Hex(0xFFFFFF, .14f));
    for (int i = 0; i < 3; ++i)
        Letrero(hints[i], px + PAD + 16, line + 26 + i * 28, 17, i == 0 && passthroughMode ? Lima : Gris);

    if (home)
        Network::Rendezvous::Connector::SendHomeTap();
    if (controller)
        SetPassthrough(!passthroughMode, "menu");
    if (leave)
    {
        Network::Rendezvous::Connector::Disconnect(); // the punched connection would otherwise stay up
        Ir(Page::Connect, "entrar");
    }
    if (home || controller || leave)
        g_streamMenuOpen = false;
}

static void SetPassthrough(bool on, const char *how)
{
    passthroughMode = on;
    SaveControllerEnabled(on);
    Network::Rendezvous::Connector::SetControllerEnabled(on);
    Network::Rendezvous::Connector::Note(std::string(on ? "Controller ON (" : "Controller OFF (") + how + ")");
    StreamMenuToast(on ? L("Control encendido", "Controller on") : L("Control apagado", "Controller off"), 2.0);
}

void RenderConnectorPlayback()
{
    // Poll() itself now called once from scenes::Host() - see its own comment.
    using Network::Rendezvous::State;
    const State connectorState = Network::Rendezvous::Connector::GetState();

    static PadState pad;
    static bool padInited = false;
    // -1 = combo not currently being timed; comboArmed requires a full
    // release before the combo can fire again, so holding past the threshold
    // doesn't toggle repeatedly for as long as it's held.
    static double comboHeldSince = -1.0;
    static bool comboArmed = true;

    static bool sessionSeen = false;
    if (connectorState == State::Connected)
    {
        if (!padInited)
        {
            padInitializeDefault(&pad);
            padInited = true;
        }
        if (!sessionSeen)
        {
            // Each stream starts with the controller as it was last left (on the first time).
            sessionSeen = true;
            passthroughMode = LoadControllerEnabled();
            Network::Rendezvous::Connector::SetControllerEnabled(passthroughMode);
            Network::Rendezvous::Connector::Note(passthroughMode ? "Controller ON (joined)" : "Controller OFF (joined)");
            StreamMenuToast(passthroughMode ? L("Control encendido", "Controller on") : L("Control apagado", "Controller off"), 2.0);
        }

        padUpdate(&pad);
        const u64 heldButtons = padGetButtons(&pad);
        const HidAnalogStickState leftStick = padGetStickPos(&pad, 0);
        const HidAnalogStickState rightStick = padGetStickPos(&pad, 1);

        const bool comboHeld = (heldButtons & PassthroughComboMask) == PassthroughComboMask;
        const double now = ImGui::GetTime();
        if (comboHeld && comboArmed)
        {
            if (comboHeldSince < 0.0)
            {
                Network::Rendezvous::Connector::Note("Controller combo detected - hold for the toggle");
                StreamMenuToast(passthroughMode ? L("Mantén para apagar el control…", "Keep holding to turn the controller off…") : L("Mantén para encender el control…", "Keep holding to turn the controller on…"), 1.2);
            }
            if (comboHeldSince < 0.0)
                comboHeldSince = now;
            if (now - comboHeldSince >= PassthroughComboHoldSeconds)
            {
                SetPassthrough(!passthroughMode, "combo held");
                comboArmed = false;
                comboHeldSince = -1.0;
            }
        }
        else if (!comboHeld)
        {
            comboHeldSince = -1.0;
            comboArmed = true;
        }

        // HOME shortcut: - + + held together for HomeComboHoldSeconds sends one HOME tap (re-arms after both are
        // released).
        static double homeHeldSince = -1.0;
        static bool homeArmed = true;
        const bool homeComboHeld = (heldButtons & HomeComboMask) == HomeComboMask;
        if (homeComboHeld && homeArmed)
        {
            if (homeHeldSince < 0.0)
                homeHeldSince = now;
            if (now - homeHeldSince >= HomeComboHoldSeconds)
            {
                Network::Rendezvous::Connector::Note("HOME shortcut (- + + held) - sending HOME");
                Network::Rendezvous::Connector::SendHomeTap();
                StreamMenuToast("HOME", 1.2);
                homeArmed = false;
                homeHeldSince = -1.0;
            }
        }
        else if (!homeComboHeld)
        {
            homeHeldSince = -1.0;
            homeArmed = true;
        }

        // The host keeps the LAST state it was sent until a new one arrives, so the combo's own buttons
        // (L+R+ZL+ZR) are not forwarded while it is fully held; turning the controller off sends one
        // explicit "everything released" (SetPassthrough -> Connector::SetControllerEnabled).
        if (passthroughMode)
        {
            // No touchscreen input from this screen - a Connector Switch's own
            // touchscreen isn't a meaningful input source for a game running
            // on a different, remote console. touchActive stays false; the
            // The host applies touch coordinates only while touch is active.
            u64 forwarded = comboHeld ? (heldButtons & ~PassthroughComboMask) : heldButtons;
            if (homeComboHeld)
                forwarded &= ~HomeComboMask;
            Network::Rendezvous::Connector::SendInputState(false, 0.0f, 0.0f, forwarded, leftStick.x, leftStick.y,
                                                           rightStick.x, rightStick.y);
        }
    }
    else
    {
        // Not connected - passthrough is meaningless and a lingering mode
        // from a previous connection on this screen must not carry over
        // silently into a fresh one.
        passthroughMode = false;
        sessionSeen = false;
        comboHeldSince = -1.0;
        comboArmed = true;
    }

    // No SetupMainWindow()/ImGui::End() here - scenes::Host() already opened
    // the main window and calls End() once after this returns,
    // same as every other Render*() page function in this file.

    // No forced redirect back to Page::Connect on anything other than State::Connected: a connection
    // that drops while this screen is showing displays that fact instead of silently vanishing.
    if (connectorState == State::Connected && ConnectorMedia::ShowVideo())
    {
        ImGui::SetCursorPos({0, 0});
        ConnectorMedia::GetVideoTexture().Draw({UI::WindowWidth, UI::WindowHeight});
    }
    // HOME/unfocused fallback (, reintroduced JPEG fallback): the
    // Host has no live H.264 to send while its own app isn't foregrounded, so
    // there's never a "first video frame" to wait for in that state - without
    // this, the screen just stays on the placeholder text below indefinitely,
    // making it impossible to see (or, with passthrough engaged, navigate)
    // the Host's own Home menu at all. Deliberately still behind the
    // State::Connected check above with live video winning whenever
    // HasFrame() is true - a still is always safe to fall back to, but never
    // preferred over real video.
    else if (connectorState == State::Connected && ConnectorMedia::ShowStill())
    {
        ImGui::SetCursorPos({0, 0});
        ConnectorMedia::DrawStillFrame({UI::WindowWidth, UI::WindowHeight});
    }
    else
    {
        const bool waiting = connectorState == State::Connected;
        if (waiting)
            Girando(640, 300, 26);
        Letrero(waiting ? L("YA CASI", "ALMOST THERE") : L("SE CORTÓ LA CONEXIÓN", "CONNECTION LOST"), 640, 380, 56, Blanco, 1, Letra::Titulo, 1);
        Parrafo(waiting                         ? L("Esperando la imagen de la otra Switch.", "Waiting for the other Switch's picture.")
                : connectorState == State::Error ? Tr(Network::Rendezvous::Connector::GetErrorMessage())
                                                 : L("La otra Switch ya no está conectada.", "The other Switch is no longer connected."),
                640, 426, 19, 760, Gris, 1);
        if (!waiting)
            Letrero(L("Toca el círculo o pulsa B para salir.", "Tap the circle or press B to leave."), 640, 500, 17, Celeste, 1);
    }

    // (: the bottom-right mode badge moved into the stream menu's hint lines / toast.)

    // the corner back arrow was replaced by the draggable stream menu circle (Home / Passthrough /
    // Exit, see RenderStreamMenu above). It is drawn after the video so the full-screen image can't paint over it,
    // and it stays on screen (semi-transparent) in passthrough mode, touch-only.
    RenderStreamMenu();
}
} // namespace

void scenes::InitHost()
{
    Network::Rendezvous::LoadServerConfig();
    Network::UpdateCheck::Start();
    // The sysmodule is the source of truth for which server the console registers with: use
    // it for the footer's reachability probe and the Settings row from the very first frame.
    // (Falls back to the SD config above if NxRemotePlay isn't running.)
    if (R_SUCCEEDED(NxRemotePlayConnect()))
    {
        char cur[64] = {};
        bool applied = false;
        if (R_SUCCEEDED(NxRemotePlayGetServer(cur)) && cur[0])
        {
            // Only trust a complete "host:port" - an old sysmodule build answered ":0" when the
            // wake feature wasn't configured, which used to replace a good
            // server with nothing and make the footer/Connect fail.
            std::string hp = cur;
            auto colon = hp.rfind(':');
            if (colon != std::string::npos && colon > 0)
            {
                const int probePort = std::atoi(hp.c_str() + colon + 1);
                const std::string host = hp.substr(0, colon);
                if (probePort > 0 && probePort <= 65535 && !host.empty())
                {
                    strncpy(g_serverDisplay, cur, sizeof(g_serverDisplay) - 1);
                    g_serverDisplay[sizeof(g_serverDisplay) - 1] = 0;
                    Network::Rendezvous::SetProbeServer(host, (uint16_t)probePort);
                    applied = true;
                }
            }
        }
        NxRemotePlayClose();
        if (!applied)
        {
            // Fall back to what LoadServerConfig read from the SD card (server.txt or the built-in default).
            std::string host;
            uint16_t port = 0;
            if (Network::Rendezvous::GetServerConfig(host, port))
            {
                const std::string shown = host + ":" + std::to_string(port);
                strncpy(g_serverDisplay, shown.c_str(), sizeof(g_serverDisplay) - 1);
                g_serverDisplay[sizeof(g_serverDisplay) - 1] = 0;
            }
        }
    }
    LoadNickname();
    LoadDeviceId();
    LoadFavorites();
    ReadLastJoinFromSd();
    CargarImagenes();
    Ir(Page::Home, "jugar");
}

void scenes::Host()
{
    SetupMainWindow("Remote Link");
    Caja(0, 0, UI::WindowWidth, UI::WindowHeight, 0, Fondo);
    // The focus ring shows while a controller is used, not while a finger is.
    if (ImGui::IsMouseDown(0))
        Mando = false;
    else if (!Mando && std::any_of(std::begin(ImGui::GetIO().NavInputs), std::end(ImGui::GetIO().NavInputs), [](float v) { return v > 0.5f; }))
    {
        Mando = true;
        GImGui->NavDisableHighlight = false;
    }

    // hoisted from RenderConnect/RenderConnectorPlayback's own
    // duplicate call sites (removed below) - Poll() drives the Rendezvous-
    // server reachability ping (Footer()'s status indicator) among other
    // things, and that needs to run on every screen, not just while actually
    // on the Connect/Playback pages, or the indicator only ever updates when
    // you happen to be looking at the one screen that used to poll it (real
    // user report: "it doesn't update on the main screen or any other
    // screen"). Single call site now - safe to call unconditionally regardless
    // of state or which page is showing.
    Network::Rendezvous::Connector::Poll();
    ReportNroFront();

    // The footer promises "B Back" on every non-Home screen, but nothing ever
    // read the Cancel input to honor it - wire it here rather than per-screen,
    // same edge-triggered pattern as Settings' own Activate/Back handling.
    // Each page goes back to the one that opened it (Volver).
    // Excludes ConnectorPlayback while passthroughMode is engaged (
    // bugfix, see passthroughMode's own comment above) - otherwise this handler
    // unconditionally exits the Playback screen on B before
    // RenderConnectorPlayback() ever gets a chance to forward that same B press
    // to the Host instead.
    static bool backHeld = false;
    const bool backPressed = ImGui::GetIO().NavInputs[ImGuiNavInput_Cancel] > 0.5f;
    const bool backSuppressed = (currentPage == Page::ConnectorPlayback) && (passthroughMode || g_streamMenuOpen);
    if (backPressed && !backHeld && !backSuppressed)
    {
        if (currentPage != Page::Home)
            Volver();
        else if (app::HasReturn())
            app::RequestExit();
    }
    backHeld = backPressed;
    // + closes the app from any menu screen. It reads the same gamepad as A/B, so a trusted viewer driving
    // the NRO can close it too. During a stream + is a game button (and half of the - + + HOME shortcut), so
    // the playback screen never closes on it; tracking the held state there as well means a + still held when
    // a stream ends does not close the app.
    static bool plusHeld = false;
    const bool plusPressed = ImGui::GetIO().NavInputs[ImGuiNavInput_Menu] > 0.5f;
    if (plusPressed && !plusHeld && currentPage != Page::ConnectorPlayback)
        app::RequestExit();
    plusHeld = plusPressed;
    // Closes RenderHost()'s held-open IPC session the frame after the user
    // actually leaves the Host screen (one frame late is harmless - nothing
    // else needs the local "nxremoteplay" service instantly). Checked before the
    // switch below since currentPage may have just changed to Host itself
    // this same frame (from a Home card press), which must NOT trigger a
    // close.
    static Page previousPage = Page::Home;
    // Leaving the playback screen by any route (including the B handler above) ends the
    // punched connection.
    if (previousPage == Page::ConnectorPlayback && currentPage != Page::ConnectorPlayback)
    {
        g_streamMenuOpen = false;
        Network::Rendezvous::Connector::Disconnect();
    }
    const auto aboutRoom = [](Page page) { return page == Page::Host || page == Page::Viewers || page == Page::Trusted; };
    if (aboutRoom(previousPage) && !aboutRoom(currentPage) && g_hostingConnected)
    {
        NxRemotePlayClose();
        g_hostingConnected = false;
    }
    if (currentPage != Page::ConnectorPlayback)
        SondearSala(aboutRoom(currentPage));

    const Page page = currentPage;
    switch (page)
    {
    case Page::Home:
        RenderHome();
        break;
    case Page::Connect:
        RenderConnect();
        break;
    case Page::Host:
        RenderHost();
        break;
    case Page::Settings:
        RenderSettings();
        break;
    case Page::Viewers:
        RenderViewers();
        break;
    case Page::Trusted:
        RenderTrusted();
        break;
    case Page::ConnectorPlayback:
        RenderConnectorPlayback();
        break;
    }
    // A focus asked for a control that is not on the page is forgotten.
    if (!PedirFoco.empty() && --g_focoVida < 0)
        PedirFoco.clear();
    previousPage = page;
    ImGui::End();
}
