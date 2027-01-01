#define IMGUI_DEFINE_MATH_OPERATORS
#include "menu.h"
#include "main.hpp"
#include "memory.h"
#include "console.h"
#include "scanner.h"
#include "features/cheat/esp.h"
#include "settings_menu.h"
#include "configs.h"
#include "skeet_ui.h"
#include "skeet_menu_bg.h"
#include <windows.h>
#include <shlobj.h>
#include <vector>
#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <cmath>

ImFont* g_menu_icon_font = nullptr;

LPCSTR Drawing::lp_window_name = "Menu";
ImVec2 Drawing::v_window_size = { 650, 550 };
ImGuiWindowFlags Drawing::window_flags = 0;
bool Drawing::b_draw = true;
bool Drawing::b_obs_bypass = false;
UI::WindowItem Drawing::lp_selected_window = { nullptr, "", "" };
int Drawing::m_i_current_tab = 0;
bool Drawing::style_inited = false;

static mem::Memory g_memory;
static size_t g_unity_base = 0;
static const char* g_init_status = "not started";
const char* Drawing::get_init_status() { return g_init_status; }

void Drawing::init_style_once()
{
    if (style_inited) return;
    style_inited = true;
}

static bool s_menu_open = true;

static void color(const char* id, float* c)
{
    ImGui::SameLine();
    ImGui::ColorEdit4(id, c, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel | ImGuiColorEditFlags_AlphaBar);
}

void Drawing::tab_visuals()
{
    using namespace esp;
    ImGui::Checkbox("Enable ESP", &g_esp_enabled);
    ImGui::Separator();
    ImGui::Columns(2, nullptr, false);

    ImGui::Checkbox("Box", &g_esp_box); color("##box", g_esp_color_box); color("##box2", g_esp_color_box_grad);
    ImGui::Checkbox("Corner box", &g_esp_corner_box);
    ImGui::Checkbox("Filled box", &g_esp_filled);
    ImGui::Checkbox("Health", &g_esp_hp); color("##hp", g_esp_color_hp_full); color("##hp2", g_esp_color_hp_low);
    ImGui::Checkbox("Health text", &g_esp_hp_show_text);
    ImGui::Checkbox("Armor", &g_esp_armor); color("##ar", g_esp_color_armor);
    ImGui::Checkbox("Name", &g_esp_name); color("##nm", g_esp_color_name);
    ImGui::Checkbox("Name gradient", &g_esp_name_gradient); color("##nm2", g_esp_color_name_grad);
    ImGui::Checkbox("Weapon", &g_esp_weapon); color("##wp", g_esp_color_weapon);
    ImGui::Checkbox("Weapon icon", &g_esp_weapon_icon);
    ImGui::Checkbox("Weapon text", &g_esp_weapon_text);

    ImGui::NextColumn();
    ImGui::Checkbox("Skeleton", &g_esp_skeleton); color("##sk", g_esp_color_skeleton);
    ImGui::Checkbox("Chams", &g_esp_hitbox_outline_fill); color("##ch", g_esp_color_hitbox_fill); color("##ch2", g_esp_color_hitbox_fill_bottom);
    ImGui::Checkbox("Glow", &g_esp_hitbox_glow); color("##gl", g_esp_glow_color); color("##gl2", g_esp_glow_color_bottom);
    ImGui::SliderFloat("Glow radius", &g_esp_glow_radius, 1.f, 30.f, "%.0f");
    ImGui::Checkbox("Snaplines top", &g_esp_snaplines_top); color("##sl", g_esp_color_snaplines);
    ImGui::Checkbox("Snaplines bottom", &g_esp_snaplines_bottom);
    ImGui::Checkbox("Out of FOV arrows", &g_esp_oof_arrows); color("##arw", g_esp_color_arrows);
    ImGui::Checkbox("Ground circle", &g_esp_circle); color("##gc", g_esp_color_circle);
    ImGui::Checkbox("Weapon switching", &g_esp_switching); color("##sw", g_esp_color_switching);
    ImGui::Checkbox("Smooth elements", &g_esp_smooth_elements);

    ImGui::Columns(1);
}

void Drawing::tab_world()
{
    using namespace esp;
    ImGui::Checkbox("Grenades", &g_esp_grenades); color("##gi", g_esp_grenade_icon_color);
    ImGui::Checkbox("Grenade timer", &g_esp_grenade_show_timer);
    ImGui::Checkbox("Grenade radius", &g_esp_grenade_show_radius);
    ImGui::Checkbox("Grenade trails", &g_esp_grenade_trails); color("##gt", g_esp_grenade_trail_color);
    ImGui::SliderFloat("Trail length", &g_esp_grenade_trail_length_sec, 0.1f, 3.f, "%.1fs");
    ImGui::SliderFloat("Smoke radius", &g_esp_smoke_radius_m, 0.5f, 8.f, "%.1fm"); color("##sm", g_esp_smoke_circle_outline_color);
    ImGui::SliderFloat("Molotov radius", &g_esp_molotov_radius_m, 0.5f, 8.f, "%.1fm"); color("##ml", g_esp_molotov_circle_outline_color);
    ImGui::Separator();
    ImGui::Checkbox("Bullet tracer", &g_esp_bullet_tracer); color("##bt", g_esp_color_bullet_tracer);
    ImGui::Checkbox("Hit marker", &g_esp_hit_marker); color("##hm", g_esp_color_hit_marker);
    ImGui::Checkbox("Hit sparks", &g_esp_hit_sparks); color("##hs", g_esp_color_hit_sparks);
    ImGui::Checkbox("Kill animation", &g_kill_animated);
    ImGui::Checkbox("Kill sound", &g_esp_kill_sound);
    ImGui::SliderFloat("Kill sound volume", &g_esp_kill_sound_volume, 0.f, 1.f, "%.2f");
}

void Drawing::tab_aim()
{
    using namespace esp;
    ImGui::Checkbox("Enable aimbot", &g_aim_enabled);
    static const char* keys[] = { "Mouse 5 (side)", "Mouse 4 (side)", "Right mouse", "Left Alt", "Left Shift" };
    static const int key_codes[] = { VK_XBUTTON2, VK_XBUTTON1, VK_RBUTTON, VK_LMENU, VK_LSHIFT };
    int key_idx = 0;
    for (int i = 0; i < 5; i++) if (key_codes[i] == g_aim_key) key_idx = i;
    ImGui::SetNextItemWidth(180);
    if (ImGui::Combo("Hold key", &key_idx, keys, 5)) g_aim_key = key_codes[key_idx];
    static const char* bones[] = { "Head", "Neck", "Chest" };
    ImGui::SetNextItemWidth(180);
    ImGui::Combo("Bone", &g_aim_bone, bones, 3);
    ImGui::SliderFloat("FOV", &g_aim_fov, 1.f, 60.f, "%.0f deg");
    ImGui::SliderFloat("Smooth", &g_aim_smooth, 1.f, 20.f, "%.1f");
    ImGui::Checkbox("Draw FOV circle", &g_aim_draw_fov);
    ImGui::Separator();
    const esp::AimProbe& a = esp::g_aim_probe;
    if (!a.valid) { ImGui::TextDisabled("join a match"); return; }
    if (!ImGui::CollapsingHeader("Angles debug")) return;
    ImGui::Text("camera (view matrix):  yaw %7.2f  pitch %7.2f", a.cam_yaw, a.cam_pitch);
    ImGui::Separator();
    ImGui::Text("eir 0x%llX", a.eir);
    ImGui::Text(" q@+08 (%.3f %.3f %.3f %.3f) -> yaw %7.2f pitch %7.2f", a.q1[0], a.q1[1], a.q1[2], a.q1[3], a.q1_yaw, a.q1_pitch);
    ImGui::Text(" q@+18 (%.3f %.3f %.3f %.3f) -> yaw %7.2f pitch %7.2f", a.q2[0], a.q2[1], a.q2[2], a.q2[3], a.q2_yaw, a.q2_pitch);
    ImGui::Separator();
    ImGui::Text("owv 0x%llX (+10..+3C as float):", a.owv);
    for (int i = 0; i < 12; i++)
    {
        ImGui::Text("  +%02X: %10.3f", 0x10 + i * 4, a.owv_raw[i]);
        if (i % 3 != 2) ImGui::SameLine();
    }
}

void Drawing::tab_misc()
{
    ImGui::Checkbox("Hide from screen capture (OBS)", &b_obs_bypass);
    ImGui::Checkbox("Debug info (F9 = memory dump)", &esp::g_esp_debug);
    ImGui::Separator();
    ImGui::TextDisabled("Init: %s", get_init_status());
    ImGui::TextDisabled("Insert - show/hide menu");
}

void Drawing::tab_config()
{
    static char new_name[64] = "";
    static int selected = -1;
    auto list = configs::list_configs();

    ImGui::BeginChild("##cfglist", ImVec2(200, 0), true);
    for (int i = 0; i < (int)list.size(); i++)
        if (ImGui::Selectable(list[i].c_str(), selected == i)) selected = i;
    ImGui::EndChild();
    ImGui::SameLine();

    ImGui::BeginGroup();
    ImGui::SetNextItemWidth(180);
    ImGui::InputText("##newcfg", new_name, sizeof(new_name));
    ImGui::SameLine();
    if (ImGui::Button("Create") && new_name[0])
    {
        std::string n = configs::sanitize_config_name(new_name);
        if (configs::create_config(n.c_str())) configs::save_config(n.c_str());
        new_name[0] = 0;
    }
    bool has_sel = selected >= 0 && selected < (int)list.size();
    if (has_sel)
    {
        const char* n = list[selected].c_str();
        if (ImGui::Button("Load", ImVec2(120, 0))) configs::load_config(n);
        if (ImGui::Button("Save", ImVec2(120, 0))) configs::save_config(n);
        if (ImGui::Button("Delete", ImVec2(120, 0))) { configs::delete_config(n); selected = -1; }
    }
    if (ImGui::Button("Open folder", ImVec2(120, 0))) configs::open_config_directory();
    const char* err = configs::last_error();
    if (err && err[0]) ImGui::TextColored(ImVec4(1, 0.4f, 0.4f, 1), "%s", err);
    ImGui::EndGroup();
}

void* Drawing::get_memory() { return &g_memory; }
size_t Drawing::get_unity_base() { return g_unity_base; }

void Drawing::try_auto_init_esp_once()
{
    static bool s_mem_inited = false;
    if (g_unity_base) return;
    if (!s_mem_inited)
    {
        Console::LogInitStage(Console::InitStage::Hook);
        if (!g_memory.Init()) { g_init_status = g_memory.m_last_error; return; }
        s_mem_inited = true;
        Scanner::SetMemoryInstance(&g_memory);
    }
    if (!g_memory.IsReady())
    {
        g_init_status = "waiting for VM capture (BlueStacks)";
        return;
    }

    mem::Memory::ReadState state{};
    if (!g_memory.IsReadyToRead(&state))
    {
        char line[128];
        snprintf(line, sizeof(line), "Memory: not ready to read (missing%s%s%s%s)\r\n",
            state.vm ? "" : " vm", state.get_cpu ? "" : " get_cpu",
            state.convert ? "" : " convert", state.orig_read ? "" : " orig_read");
        Console::LogInitLine(line);
        g_init_status = "memory not ready to read";
        return;
    }

    const auto search = Scanner::FindLibUnity();
    const size_t base = search.base;
    if (!base)
    {
        const char* reason = "not_found";
        g_init_status = "libunity.so not found";
        if (search.failure == Scanner::LibUnitySearchFailure::PermissionDenied)
        {
            reason = "permission_denied";
            g_init_status = "maps: access denied";
        }
        else if (search.failure == Scanner::LibUnitySearchFailure::RootUnavailable)
        {
            reason = "su_unavailable";
            g_init_status = "maps: su unavailable";
        }
        else if (search.failure == Scanner::LibUnitySearchFailure::VmmEmpty)
        {
            reason = "vmm_empty";
            g_init_status = "VMM: no libunity.so candidate";
        }
        Console::LogDiagnostic("Menu: libunity search failed reason=%s", reason);
        return;
    }
    // The 64-byte ELF header of libunity is distinctive enough to identify the game's address space.
    uint8_t hdr[64] = {};
    Console::LogInitLine("g_memory.Read(base, hdr) before\r\n");
    const bool headerRead = g_memory.Read(base, hdr, sizeof(hdr));
    Console::LogInitLine("g_memory.Read(base, hdr) after\r\n");
    if (!headerRead || memcmp(hdr, "\x7F" "ELF", 4) != 0) { g_init_status = "libunity header unreadable"; return; }

    Console::LogInitLine("g_memory.PinProcess before\r\n");
    const bool pinned = g_memory.PinProcess(base, hdr, sizeof(hdr), 3000);
    Console::LogInitLine("g_memory.PinProcess after\r\n");
    if (!pinned) { g_init_status = "cr3 pin failed"; return; }
    g_unity_base = base;
    static char s_ok[96];
    snprintf(s_ok, sizeof(s_ok), "libunity.so 0x%zX, cr3=0x%llX mode=%d",
        base, (unsigned long long)g_memory.PinnedCr3(), g_memory.PagingMode());
    g_init_status = s_ok;
}

static ImTextureID CreateFallbackLogoTexture(ID3D11Device* device)
{
    const int sz = 128;
    std::vector<uint32_t> pixels(sz * sz, 0);
    float cx = sz / 2.f, cy = sz / 2.f, r = sz / 2.f - 2.f;
    for (int y = 0; y < sz; ++y)
    {
        for (int x = 0; x < sz; ++x)
        {
            float dx = x - cx, dy = y - cy;
            float dist = sqrtf(dx * dx + dy * dy);
            if (dist > r) continue;
            float t = dist / r;
            float alpha = (t > 0.85f) ? (1.f - (t - 0.85f) / 0.15f) : 1.f;
            uint8_t cr = (uint8_t)(180 * (1.f - t * 0.5f));
            uint8_t cg = (uint8_t)(60 + 120 * t);
            uint8_t cb = (uint8_t)(220);
            uint8_t ca = (uint8_t)(alpha * 255.f);
            pixels[y * sz + x] = (ca << 24) | (cb << 16) | (cg << 8) | cr;
        }
    }
    const char* text = "F";
    int tx = sz / 2 - 4, ty = sz / 2 - 8;
    for (int dy = -1; dy <= 12; ++dy)
        for (int dx = -1; dx <= 8; ++dx)
        {
            int px = tx + dx, py = ty + dy;
            if (px < 0 || py < 0 || px >= sz || py >= sz) continue;
            bool lit = false;
            if (dx >= 0 && dx < 8 && dy >= 0 && dy < 12)
            {
                if (dy < 2) lit = true;
                else if (dx < 2) lit = true;
                else if (dy >= 5 && dy <= 6 && dx < 6) lit = true;
            }
            if (lit) pixels[py * sz + px] = 0xFFFFFFFF;
        }

    D3D11_TEXTURE2D_DESC desc = {};
    desc.Width = sz; desc.Height = sz;
    desc.MipLevels = 1; desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA sub = {};
    sub.pSysMem = pixels.data();
    sub.SysMemPitch = sz * 4;
    ID3D11Texture2D* tex = nullptr;
    if (FAILED(device->CreateTexture2D(&desc, &sub, &tex)) || !tex) return 0;
    D3D11_SHADER_RESOURCE_VIEW_DESC srvd = {};
    srvd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvd.Texture2D.MipLevels = 1;
    ID3D11ShaderResourceView* srv = nullptr;
    HRESULT hr = device->CreateShaderResourceView(tex, &srvd, &srv);
    tex->Release();
    if (FAILED(hr) || !srv) return 0;
    return (ImTextureID)srv;
}

static std::string GetLogoPath()
{
    char docs[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathA(nullptr, CSIDL_PERSONAL, nullptr, SHGFP_TYPE_CURRENT, docs)))
    {
        std::string p = std::string(docs) + "\\FloweringRecode\\logo.png";
        if (GetFileAttributesA(p.c_str()) != INVALID_FILE_ATTRIBUTES)
            return p;
    }
    const char* paths[] = {
        "C:\\getero_assets\\flowering.png",
        "C:\\getero_assets\\logo.png",
        "logo.png",
    };
    for (auto& path : paths)
        if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES)
            return path;
    return {};
}

void GeteroMenu_Initialize(ImGuiIO& io, ID3D11Device* device, ID3D11DeviceContext* ctx)
{
    g_pd3dDevice = device;
    g_pd3dDeviceContext = ctx;

    getero::ctx = std::make_unique<getero::CCore>();

    getero::CGraphics::m_device = device;
    getero::CGraphics::m_deviceContext = ctx;

    getero::ctx->alice->ui->init();
    getero::ctx->alice->fonts->init();
    getero::ctx->alice->themes->addDefaults();

    std::string logoPath = GetLogoPath();
    if (!logoPath.empty())
        alice::CUserInterface::logo = getero::ctx->graphics->loadTextureFromFile(logoPath.c_str());
    else
        alice::CUserInterface::logo = CreateFallbackLogoTexture(device);

    alice::CUserInterface::profile_picture = 0;
}

void GeteroMenu_Render()
{
    if (!getero::ctx) return;

    getero::ctx->alice->ui->render();
    getero::ctx->alice->alerts->render();
    getero::ctx->alice->widgets->render();
}

bool GeteroMenu_IsOpen()
{
    if (!getero::ctx) return false;
    return getero::ctx->alice->ui->isPresented();
}

bool Drawing::is_active() { return s_menu_open; }

// gamesense/skeet menu (after loohvh/skeet-menu-), built from skeet_ui widgets.
void Drawing::draw()
{
    if (GetAsyncKeyState(VK_INSERT) & 1)
        s_menu_open = !s_menu_open;
    if (!s_menu_open)
        return;

    static ImTextureID s_bg = 0;
    if (!s_bg) s_bg = (ImTextureID)UI::LoadImageTextureFromMemory(skeet_menu_bg_png, sizeof(skeet_menu_bg_png));

    using namespace esp;
    if (!skeet::begin_window("getero.cc", nullptr, s_bg)) { skeet::end_window(); return; }

    static const skeet::Icon icons[5] = { skeet::Icon::Aim, skeet::Icon::Visuals, skeet::Icon::World, skeet::Icon::Misc, skeet::Icon::Config };
    skeet::begin_tabs(5);
    for (int i = 0; i < 5; i++)
        if (skeet::tab(icons[i], m_i_current_tab == i)) m_i_current_tab = i;
    skeet::end_tabs();

    skeet::begin_content();
    switch (m_i_current_tab)
    {
    case 0: // aim
    {
        if (skeet::begin_group("Aimbot", 0, 24.f, 506.f))
        {
            skeet::checkbox("Enabled", &g_aim_enabled); skeet::keybind("##aimkey", &g_aim_key);
            static const char* bones[] = { "Head", "Neck", "Chest" };
            skeet::combo("Target bone", &g_aim_bone, bones, 3);
            skeet::slider_float("Field of view", &g_aim_fov, 1.f, 60.f, "%.0f\xC2\xB0");
            skeet::slider_float("Smoothing", &g_aim_smooth, 1.f, 20.f, "%.1f");
            skeet::checkbox("Visible check", &g_aim_vis_check);
            skeet::checkbox("Draw FOV", &g_aim_draw_fov);
        }
        skeet::end_group();
        if (skeet::begin_group("Info", 1, 24.f, 506.f))
        {
            char buf[96];
            snprintf(buf, sizeof(buf), "Walls: %d boxes", g_vis_box_count);
            if (g_vis_box_count == 0)
            {
                static const char* stages[] = { "TypeInfo", "class name", "class", "instance" };
                snprintf(buf, sizeof(buf), "Walls: searching (%s)", stages[g_vis_stage < 0 || g_vis_stage > 3 ? 0 : g_vis_stage]);
            }
            skeet::label(buf, g_vis_box_count == 0);
            if (g_vis_box_count == 0)
            {
                snprintf(buf, sizeof(buf), "  %.0f%%  names %d  passes %d", g_vis_progress * 100.f, g_vis_strings, g_vis_passes);
                skeet::label(buf, true);
            }
            skeet::label(get_init_status(), true);
            const esp::AimProbe& a = esp::g_aim_probe;
            if (a.valid)
            {
                snprintf(buf, sizeof(buf), "Yaw %.1f  Pitch %.1f", a.cam_yaw, a.cam_pitch);
                skeet::label(buf, true);
            }
            skeet::slider_float("Mouse speed X", &g_aim_px_per_deg[0], 1.f, 120.f, "%.1f px/\xC2\xB0");
            skeet::slider_float("Mouse speed Y", &g_aim_px_per_deg[1], 1.f, 120.f, "%.1f px/\xC2\xB0");
            skeet::label(g_aim_target ? "Target: locked" : "Target: none", !g_aim_target);
        }
        skeet::end_group();
        break;
    }
    case 1: // visuals
    {
        if (skeet::begin_group("Player ESP", 0, 24.f, 506.f))
        {
            skeet::checkbox("Enabled", &g_esp_enabled);
            skeet::checkbox("Visible check", &g_esp_vis_check); skeet::color("##inv", g_esp_color_invisible);
            skeet::checkbox("Bounding box", &g_esp_box); skeet::color("##box", g_esp_color_box);
            skeet::checkbox("Corner box", &g_esp_corner_box);
            skeet::checkbox("Filled box", &g_esp_filled);
            skeet::checkbox("Health bar", &g_esp_hp); skeet::color("##hp", g_esp_color_hp_full);
            skeet::checkbox("Health text", &g_esp_hp_show_text);
            skeet::checkbox("Armor bar", &g_esp_armor); skeet::color("##ar", g_esp_color_armor);
            skeet::checkbox("Name", &g_esp_name); skeet::color("##nm", g_esp_color_name);
            skeet::checkbox("Name gradient", &g_esp_name_gradient); skeet::color("##nm2", g_esp_color_name_grad);
            skeet::checkbox("Weapon text", &g_esp_weapon_text); skeet::color("##wp", g_esp_color_weapon);
            skeet::checkbox("Weapon icon", &g_esp_weapon_icon);
            skeet::checkbox("Weapon", &g_esp_weapon);
            skeet::checkbox("Weapon switching", &g_esp_switching); skeet::color("##sw", g_esp_color_switching);
            skeet::checkbox("Out of FOV arrow", &g_esp_oof_arrows); skeet::color("##arw", g_esp_color_arrows);
            skeet::checkbox("Smooth elements", &g_esp_smooth_elements);
        }
        skeet::end_group();
        if (skeet::begin_group("Models", 1, 24.f, 300.f))
        {
            skeet::checkbox("Skeleton", &g_esp_skeleton); skeet::color("##sk", g_esp_color_skeleton);
            skeet::checkbox("Chams", &g_esp_hitbox_outline_fill); skeet::color("##ch", g_esp_color_hitbox_fill);
            skeet::checkbox("Glow", &g_esp_hitbox_glow); skeet::color("##gl", g_esp_glow_color);
            skeet::slider_float("Glow radius", &g_esp_glow_radius, 1.f, 30.f, "%.0fpx");
            skeet::checkbox("Ground circle", &g_esp_circle); skeet::color("##gc", g_esp_color_circle);
        }
        skeet::end_group();
        if (skeet::begin_group("Lines", 1, 342.f, 188.f))
        {
            skeet::checkbox("Snaplines top", &g_esp_snaplines_top); skeet::color("##sl", g_esp_color_snaplines);
            skeet::checkbox("Snaplines bottom", &g_esp_snaplines_bottom);
            skeet::checkbox("Bullet tracer", &g_esp_bullet_tracer); skeet::color("##bt", g_esp_color_bullet_tracer);
        }
        skeet::end_group();
        break;
    }
    case 2: // world
    {
        if (skeet::begin_group("Grenades", 0, 24.f, 506.f))
        {
            skeet::checkbox("Grenades", &g_esp_grenades); skeet::color("##gi", g_esp_grenade_icon_color);
            skeet::checkbox("Timer", &g_esp_grenade_show_timer);
            skeet::checkbox("Radius", &g_esp_grenade_show_radius);
            skeet::checkbox("Trails", &g_esp_grenade_trails); skeet::color("##gt", g_esp_grenade_trail_color);
            skeet::slider_float("Trail length", &g_esp_grenade_trail_length_sec, 0.1f, 3.f, "%.1fs");
        }
        skeet::end_group();
        if (skeet::begin_group("Effects", 1, 24.f, 506.f))
        {
            skeet::label("Smoke radius"); skeet::color("##sm", g_esp_smoke_circle_outline_color);
            skeet::slider_float("##smr", &g_esp_smoke_radius_m, 0.5f, 8.f, "%.1fm");
            skeet::label("Molotov radius"); skeet::color("##ml", g_esp_molotov_circle_outline_color);
            skeet::slider_float("##mlr", &g_esp_molotov_radius_m, 0.5f, 8.f, "%.1fm");
        }
        skeet::end_group();
        break;
    }
    case 3: // misc
    {
        if (skeet::begin_group("Miscellaneous", 0, 24.f, 506.f))
        {
            skeet::checkbox("Hit marker", &g_esp_hit_marker); skeet::color("##hm", g_esp_color_hit_marker);
            skeet::checkbox("Hit sparks", &g_esp_hit_sparks); skeet::color("##hs", g_esp_color_hit_sparks);
            skeet::checkbox("Kill animation", &g_kill_animated);
            skeet::checkbox("Kill sound", &g_esp_kill_sound);
            skeet::slider_float("Kill sound volume", &g_esp_kill_sound_volume, 0.f, 1.f, "%.2f");
        }
        skeet::end_group();
        if (skeet::begin_group("Settings", 1, 24.f, 506.f))
        {
            skeet::checkbox("Hide from screen capture", &b_obs_bypass);
            skeet::checkbox("Debug info", &esp::g_esp_debug);
            static float accent_f[4] = { 149 / 255.f, 199 / 255.f, 59 / 255.f, 1.f };
            skeet::label("Menu accent");
            if (skeet::color("##accent", accent_f, false))
                skeet::accent = ImGui::ColorConvertFloat4ToU32(ImVec4(accent_f[0], accent_f[1], accent_f[2], 1.f));
            skeet::label("Insert - show / hide menu", true);
        }
        skeet::end_group();
        break;
    }
    case 4: // config
    {
        static char new_name[64] = "";
        static std::string selected;
        const auto list = configs::list_configs();
        if (!selected.empty() && std::find(list.begin(), list.end(), selected) == list.end())
            selected.clear();
        if (skeet::begin_group("Configs", 0, 24.f, 506.f))
        {
            for (int i = 0; i < (int)list.size(); i++)
            {
                ImVec2 p = ImGui::GetCursorScreenPos();
                ImGui::PushID(i);
                if (ImGui::InvisibleButton("##cfg", ImVec2(ImGui::GetContentRegionAvail().x, 18))) selected = list[i];
                bool hov = ImGui::IsItemHovered();
                ImGui::PopID();
                ImDrawList* dl = ImGui::GetWindowDrawList();
                if (hov) dl->AddRectFilled(p + ImVec2(10, 0), p + ImVec2(ImGui::GetWindowWidth() - 10, 18), IM_COL32(28, 28, 28, 255));
                dl->AddText(skeet::font_main, skeet::font_main->FontSize, p + ImVec2(20, 2), selected == list[i] ? skeet::accent : IM_COL32(191, 191, 191, 255), list[i].c_str());
            }
            if (list.empty()) skeet::label("no configs yet", true);
        }
        skeet::end_group();
        if (skeet::begin_group("Actions", 1, 24.f, 506.f))
        {
            ImGui::SetCursorPosX(39.f);
            ImGui::PushItemWidth(159.f);
            ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32(31, 31, 31, 255));
            ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(10, 10, 10, 255));
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.f);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.f);
            ImGui::InputTextWithHint("##newcfg", "config name", new_name, sizeof(new_name));
            ImGui::PopStyleVar(2);
            ImGui::PopStyleColor(2);
            ImGui::PopItemWidth();
            if (skeet::button("Create") && new_name[0])
            {
                const std::string name = configs::sanitize_config_name(new_name);
                if (configs::create_config(name.c_str()))
                {
                    selected = name;
                    new_name[0] = 0;
                }
            }
            if (!selected.empty())
            {
                if (skeet::button("Load")) configs::load_config(selected.c_str());
                if (skeet::button("Save")) configs::save_config(selected.c_str());
                if (skeet::button("Delete") && configs::delete_config(selected.c_str()))
                    selected.clear();
            }
            if (skeet::button("Open folder")) configs::open_config_directory();
            const char* err = configs::last_error();
            if (err && err[0]) skeet::label(err, true);
        }
        skeet::end_group();
        break;
    }
    }
    skeet::end_content();
    skeet::end_window();
}
