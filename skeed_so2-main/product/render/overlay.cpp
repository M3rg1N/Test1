#include "overlay.h"
#include "menu.h"
#include "console.h"
#include "backend/imgui/imgui_freetype.h"
#include "features/cheat/esp.h"
#include "glow_shader.h"
#include "memory.h"
#include "scanner.h"
#include "font.h"
#include "icons.h"
#include "weapon_icons_so2.h"
#include "skeet_ui.h"
#include "settings_menu.h"
#include "kill_sound.h"
#include "main.hpp"
#include <cmath>
#include <exception>

#define STB_IMAGE_IMPLEMENTATION
#include "getero/thirdparty/stb_image.hpp"

static ImTextureID LoadImageTexture(ID3D11Device* device, const char* path)
{
	int w = 0, h = 0, ch = 0;
	unsigned char* pixels = stbi_load(path, &w, &h, &ch, 4);
	if (!pixels || w <= 0 || h <= 0) return 0;
	ID3D11ShaderResourceView* srv = nullptr;
	{
		D3D11_TEXTURE2D_DESC desc = {};
		desc.Width = (UINT)w;
		desc.Height = (UINT)h;
		desc.MipLevels = 1;
		desc.ArraySize = 1;
		desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		desc.SampleDesc.Count = 1;
		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		desc.CPUAccessFlags = 0;
		D3D11_SUBRESOURCE_DATA sub = {};
		sub.pSysMem = pixels;
		sub.SysMemPitch = (UINT)(w * 4);
		sub.SysMemSlicePitch = 0;
		ID3D11Texture2D* tex = nullptr;
		HRESULT hr = device->CreateTexture2D(&desc, &sub, &tex);
		stbi_image_free(pixels);
		if (FAILED(hr) || !tex) return 0;
		D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
		srvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		srvDesc.Texture2D.MipLevels = 1;
		srvDesc.Texture2D.MostDetailedMip = 0;
		hr = device->CreateShaderResourceView(tex, &srvDesc, &srv);
		tex->Release();
		if (FAILED(hr) || !srv) return 0;
	}
	return (ImTextureID)srv;
}

static ImTextureID LoadImageTextureFromMemoryImpl(ID3D11Device* device, const unsigned char* data, size_t size)
{
	if (!data || size == 0 || !device) return 0;
	int w = 0, h = 0, ch = 0;
	unsigned char* pixels = stbi_load_from_memory(data, (int)size, &w, &h, &ch, 4);
	if (!pixels || w <= 0 || h <= 0) return 0;
	ID3D11ShaderResourceView* srv = nullptr;
	{
		D3D11_TEXTURE2D_DESC desc = {};
		desc.Width = (UINT)w;
		desc.Height = (UINT)h;
		desc.MipLevels = 1;
		desc.ArraySize = 1;
		desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		desc.SampleDesc.Count = 1;
		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		desc.CPUAccessFlags = 0;
		D3D11_SUBRESOURCE_DATA sub = {};
		sub.pSysMem = pixels;
		sub.SysMemPitch = (UINT)(w * 4);
		sub.SysMemSlicePitch = 0;
		ID3D11Texture2D* tex = nullptr;
		HRESULT hr = device->CreateTexture2D(&desc, &sub, &tex);
		stbi_image_free(pixels);
		if (FAILED(hr) || !tex) return 0;
		D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
		srvDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		srvDesc.Texture2D.MipLevels = 1;
		srvDesc.Texture2D.MostDetailedMip = 0;
		hr = device->CreateShaderResourceView(tex, &srvDesc, &srv);
		tex->Release();
		if (FAILED(hr) || !srv) return 0;
	}
	return (ImTextureID)srv;
}

void* UI::LoadImageTextureFromMemory(const unsigned char* data, size_t size)
{
	return pd3dDevice ? (void*)LoadImageTextureFromMemoryImpl(pd3dDevice, data, size) : nullptr;
}

ID3D11Device* UI::pd3dDevice = nullptr;
ID3D11DeviceContext* UI::pd3dDeviceContext = nullptr;
IDXGISwapChain* UI::pSwapChain = nullptr;
ID3D11RenderTargetView* UI::pMainRenderTargetView = nullptr;
bool UI::bInit = false;
HWND UI::hTargetWindow = nullptr;
BOOL UI::bTargetSet = FALSE;
DWORD UI::dTargetPID = 0;

HMODULE UI::hCurrentModule = nullptr;

bool UI::CreateDeviceD3D(HWND hWnd)
{
    DXGI_SWAP_CHAIN_DESC sd;
    ZeroMemory(&sd, sizeof(sd));
    sd.BufferCount = 2;
    sd.BufferDesc.Width = 0;
    sd.BufferDesc.Height = 0;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hWnd;
    sd.SampleDesc.Count = 1;
    sd.SampleDesc.Quality = 0;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    const UINT createDeviceFlags = 0;
    D3D_FEATURE_LEVEL featureLevel;
    const D3D_FEATURE_LEVEL featureLevelArray[2] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0, };
    HRESULT res = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, createDeviceFlags, featureLevelArray, 2, D3D11_SDK_VERSION, &sd, &pSwapChain, &pd3dDevice, &featureLevel, &pd3dDeviceContext);
    if (res == DXGI_ERROR_UNSUPPORTED)
        res = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, createDeviceFlags, featureLevelArray, 2, D3D11_SDK_VERSION, &sd, &pSwapChain, &pd3dDevice, &featureLevel, &pd3dDeviceContext);
    Console::LogDiagnostic("UI::CreateDeviceD3D D3D11CreateDeviceAndSwapChain after: hr=0x%08lX", static_cast<DWORD>(res));
    if (res != S_OK)
        return false;

    if (!CreateRenderTarget())
        return false;
    RECT cr = {};
    GetClientRect(hWnd, &cr);
    int w = cr.right - cr.left;
    int h = cr.bottom - cr.top;
    if (w <= 0 || h <= 0) {
        w = GetSystemMetrics(SM_CXSCREEN);
        h = GetSystemMetrics(SM_CYSCREEN);
    }
    Console::LogDiagnostic("UI::CreateDeviceD3D glow_shader::init before");
    const bool glowInitialized = glow_shader::init(pd3dDevice, w, h);
    Console::LogDiagnostic("UI::CreateDeviceD3D glow_shader::init after: ok=%d", glowInitialized);
    return true;
}

/**
    @brief : Function that create the render target.
**/
bool UI::CreateRenderTarget()
{
    ID3D11Texture2D* pBackBuffer = nullptr;
    const HRESULT bufferResult = pSwapChain->GetBuffer(0, IID_PPV_ARGS(&pBackBuffer));
    Console::LogDiagnostic("UI::CreateRenderTarget GetBuffer after: hr=0x%08lX", static_cast<DWORD>(bufferResult));
    if (FAILED(bufferResult) || !pBackBuffer)
        return false;

    const HRESULT viewResult = pd3dDevice->CreateRenderTargetView(pBackBuffer, nullptr, &pMainRenderTargetView);
    pBackBuffer->Release();
    Console::LogDiagnostic("UI::CreateRenderTarget CreateRenderTargetView after: hr=0x%08lX", static_cast<DWORD>(viewResult));
    Console::LogDiagnostic("UI::CreateRenderTarget after: target=%p", static_cast<void*>(pMainRenderTargetView));
    return SUCCEEDED(viewResult) && pMainRenderTargetView != nullptr;
}

/**
    @brief : Function that release the render target.
**/
void UI::CleanupRenderTarget()
{
    if (pMainRenderTargetView)
    {
        pMainRenderTargetView->Release();
        pMainRenderTargetView = nullptr;
    }
}

/**
    @brief : Function that release the D3D11 device.
**/
void UI::CleanupDeviceD3D()
{
    glow_shader::shutdown();
    CleanupRenderTarget();
    if (pSwapChain)
    {
        pSwapChain->Release();
        pSwapChain = nullptr;
    }

    if (pd3dDeviceContext)
    {
        pd3dDeviceContext->Release();
        pd3dDeviceContext = nullptr;
    }

    if (pd3dDevice)
    {
        pd3dDevice->Release();
        pd3dDevice = nullptr;
    }
}

#ifndef WM_DPICHANGED
#define WM_DPICHANGED 0x02E0 // From Windows SDK 8.1+ headers
#endif
#ifndef WDA_EXCLUDEFROMCAPTURE
#define WDA_EXCLUDEFROMCAPTURE 0x00000011 // Win10 2004+: exclude from screen capture (OBS, etc.)
#endif

/**
    @brief : Window message handler (https://learn.microsoft.com/en-us/windows/win32/api/winuser/nc-winuser-wndproc).
**/
LRESULT WINAPI UI::WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam))
        return true;

    switch (msg)
    {
    case WM_SIZE:
        if (pSwapChain && pd3dDeviceContext && wParam != SIZE_MINIMIZED)
        {
            pd3dDeviceContext->OMSetRenderTargets(0, nullptr, nullptr);
            CleanupRenderTarget();
            const UINT width = LOWORD(lParam);
            const UINT height = HIWORD(lParam);
            const HRESULT result = pSwapChain->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0);
            if (FAILED(result))
                Console::LogDiagnostic("UI::WndProc ResizeBuffers failed: hr=0x%08lX size=%ux%u",
                    static_cast<DWORD>(result), width, height);

            // After a failed resize, try to recover the view of the existing back buffer.
            if (CreateRenderTarget() && SUCCEEDED(result))
                glow_shader::resize(static_cast<int>(width), static_cast<int>(height));
        }
        return 0;

    case WM_SYSCOMMAND:
        if ((wParam & 0xfff0) == SC_KEYMENU)
            return 0;
        break;

    case WM_DESTROY:
        ::PostQuitMessage(0);
        return 0;

    default:
        break;
    }
    return ::DefWindowProc(hWnd, msg, wParam, lParam);
}

/**
    @brief : Function that create the overlay window and more.
**/
void UI::Render() try
{
    Console::LogDiagnostic("UI::Render enter: thread_id=%lu", GetCurrentThreadId());
    if (Scanner::RunTestProbeIfRequested(hCurrentModule, *static_cast<mem::Memory*>(Drawing::get_memory())))
        return;
    ImGui_ImplWin32_EnableDpiAwareness();

    WNDCLASSEX wc;
    wc.cbClsExtra = NULL;
    wc.cbSize = sizeof(WNDCLASSEX);
    wc.cbWndExtra = NULL;
    wc.hbrBackground = (HBRUSH)CreateSolidBrush(RGB(0, 0, 0));
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.hIcon = LoadIcon(nullptr, IDI_APPLICATION);
    wc.hIconSm = LoadIcon(nullptr, IDI_APPLICATION);
    wc.hInstance = GetModuleHandle(nullptr);
    wc.lpfnWndProc = WndProc;
    wc.lpszClassName = _T("D3D11 Overlay ImGui");
    wc.lpszMenuName = nullptr;
    wc.style = CS_VREDRAW | CS_HREDRAW;

    ::RegisterClassEx(&wc);
    const HWND hwnd = ::CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_LAYERED | WS_EX_NOACTIVATE,
        wc.lpszClassName, _T("D3D11 Overlay ImGui"),
        WS_POPUP,
        0, 0,
        GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN),
        nullptr, nullptr, wc.hInstance, nullptr);
    const DWORD windowError = GetLastError();
    Console::LogDiagnostic("UI::Render CreateWindowExW after: hwnd=%p last_error=%lu", static_cast<void*>(hwnd), windowError);

    SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA);
    const MARGINS margin = { -1, 0, 0, 0 };
    DwmExtendFrameIntoClientArea(hwnd, &margin);

    const bool deviceCreated = CreateDeviceD3D(hwnd);
    const DWORD deviceError = GetLastError();
    Console::LogDiagnostic("UI::Render CreateDeviceD3D after: ok=%d last_error=%lu", deviceCreated, deviceError);
    if (!deviceCreated)
    {
        CleanupDeviceD3D();
        ::UnregisterClass(wc.lpszClassName, wc.hInstance);
        return;
    }

    ::ShowWindow(hwnd, SW_SHOWDEFAULT);
    ::UpdateWindow(hwnd);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO(); (void)io;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;


    ImGui::StyleColorsDark();

    const HMONITOR monitor = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info = {};
    info.cbSize = sizeof(MONITORINFO);
    GetMonitorInfo(monitor, &info);
    const int monitor_height = info.rcMonitor.bottom - info.rcMonitor.top;

    const bool imguiWin32 = ImGui_ImplWin32_Init(hwnd);
    Console::LogDiagnostic("UI::Render ImGui_ImplWin32_Init after: ok=%d", imguiWin32);
    const bool imguiDx11 = ImGui_ImplDX11_Init(pd3dDevice, pd3dDeviceContext);
    Console::LogDiagnostic("UI::Render ImGui_ImplDX11_Init after: ok=%d", imguiDx11);

    GeteroMenu_Initialize(io, pd3dDevice, pd3dDeviceContext);

    ImFont* font_default = io.Fonts->Fonts.empty() ? nullptr : io.Fonts->Fonts[0];
    if (!font_default)
        font_default = io.Fonts->AddFontDefault();
    if (font_default) {
        io.FontDefault = font_default;
        product_font::mainfont = font_default;
    }

    ImFontConfig font_cfg_name = {};
    font_cfg_name.OversampleH = 1;
    font_cfg_name.OversampleV = 1;
    font_cfg_name.PixelSnapH = true;
    esp::g_esp_font_name = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\verdana.ttf", 12.0f, &font_cfg_name, io.Fonts->GetGlyphRangesCyrillic());
    ImFontConfig font_cfg_hp = {};
    font_cfg_hp.FontDataOwnedByAtlas = false;
    esp::g_esp_font_hp = io.Fonts->AddFontFromMemoryTTF(smallPixel, (int)sizeof(smallPixel), 10.0f, &font_cfg_hp, io.Fonts->GetGlyphRangesCyrillic());
    if (!esp::g_esp_font_hp)
        esp::g_esp_font_hp = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\consola.ttf", 10.0f);
    if (!esp::g_esp_font_hp)
        esp::g_esp_font_hp = font_default;

    ImFontConfig font_cfg_weapons = {};
    font_cfg_weapons.FontDataOwnedByAtlas = false;
    font_cfg_weapons.OversampleH = 1;
    font_cfg_weapons.OversampleV = 1;
    font_cfg_weapons.PixelSnapH = true;
    esp::g_esp_font_weapons = io.Fonts->AddFontFromMemoryTTF(Weapons, (int)sizeof(Weapons), 28.0f, &font_cfg_weapons, io.Fonts->GetGlyphRangesDefault());

    skeet::load_fonts(io);

    ImFontConfig font_cfg_wicons = {};
    font_cfg_wicons.FontDataOwnedByAtlas = false;
    font_cfg_wicons.OversampleH = 2;
    font_cfg_wicons.OversampleV = 2;
    esp::g_esp_font_wicons = io.Fonts->AddFontFromMemoryTTF((void*)wicons_ttf, (int)sizeof(wicons_ttf), 28.0f, &font_cfg_wicons, io.Fonts->GetGlyphRangesDefault());

    ImFontConfig font_cfg_icon = {};
    font_cfg_icon.FontDataOwnedByAtlas = false;
    font_cfg_icon.OversampleH = 1;
    font_cfg_icon.OversampleV = 1;
    font_cfg_icon.PixelSnapH = true;
    g_menu_icon_font = io.Fonts->AddFontFromMemoryTTF(icomoon, (int)sizeof(icomoon), 36.0f, &font_cfg_icon, io.Fonts->GetGlyphRangesDefault());

    io.Fonts->Build();
    ImGui::GetIO().IniFilename = nullptr;
    Console::LogDiagnostic("UI::Render ImGui init after");

    const ImVec4 clear_color = ImVec4(0.0f, 0.0f, 0.0f, 0.0f);

    bInit = true;

    bool bDone = false;

    // FPS limiter target
    const int kTargetFps = 240;
    const double kTargetFrameMs = 1000.0 / (double)kTargetFps;
    LARGE_INTEGER perfFreq = {}, frameStart = {};
    QueryPerformanceFrequency(&perfFreq);
    QueryPerformanceCounter(&frameStart);

    // Throttle window rect updates (avoid EnumWindows every frame)
    static uint64_t s_lastWindowUpdate = 0;
    const uint64_t kWindowUpdateIntervalMs = 100;
    unsigned int diagnosticFrame = 0;
    constexpr uint64_t unityRetryIntervalMs = 3000;
    uint64_t nextUnityAttempt = GetTickCount64() + 1000;

    while (!bDone)
    {
        MSG msg;
        while (::PeekMessage(&msg, nullptr, 0U, 0U, PM_REMOVE))
        {
            ::TranslateMessage(&msg);
            ::DispatchMessage(&msg);
            if (msg.message == WM_QUIT)
                bDone = true;
        }
        if (bDone)
            break;

        const bool traceFrame = diagnosticFrame < 10;
        if (traceFrame)
            Console::LogDiagnostic("UI::Render frame %u begin", ++diagnosticFrame);

        uint64_t nowMs = (uint64_t)GetTickCount64();
        if (nowMs - s_lastWindowUpdate >= kWindowUpdateIntervalMs)
        {
            UpdWindowInfo();
            s_lastWindowUpdate = nowMs;
        }
        RECT overlayRect = GetOverlayRect();
        int width = overlayRect.right - overlayRect.left;
        int height = overlayRect.bottom - overlayRect.top;
        SetWindowPos(hwnd, HWND_TOPMOST, overlayRect.left, overlayRect.top, width, height, SWP_NOACTIVATE);

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        if (Drawing::get_unity_base() == 0 && GetTickCount64() >= nextUnityAttempt)
        {
            Drawing::try_auto_init_esp_once();
            nextUnityAttempt = GetTickCount64() + unityRetryIntervalMs;
        }

        mem::Memory* pMem = (mem::Memory*)Drawing::get_memory();
        size_t unityBase = Drawing::get_unity_base();
        if (esp::g_esp_debug)
        {
            char st[256];
            snprintf(st, sizeof(st), "[init] %s | mem_ready=%d | unity=0x%llX",
                Drawing::get_init_status(), (pMem && pMem->IsReadyToRead()) ? 1 : 0, (unsigned long long)unityBase);
            ImDrawList* fg = ImGui::GetForegroundDrawList();
            fg->AddText(ImVec2(11, 101), IM_COL32(0, 0, 0, 255), st);
            fg->AddText(ImVec2(10, 100), IM_COL32(255, 255, 0, 255), st);
        }
        if (pMem && pMem->IsReady() && unityBase != 0)
        {
            // Обновляем указатели менеджера/локального игрока/словаря каждый кадр (раньше раз в 2 с — из‑за этого ESP мог пропадать).
            esp::refresh_client_world(pMem, unityBase);
            if (esp::g_client_world != 0)
            {
                esp::update_view_matrix(pMem, unityBase);
                esp::update_players(pMem, unityBase);
                esp::update_aim_probe(pMem);
                esp::update_aimbot(pMem);
                esp::update_grenades(pMem);
                ImDrawList* bg = ImGui::GetBackgroundDrawList();
                if (bg)
                {
                    ImVec2 ds = ImGui::GetIO().DisplaySize;
                    esp::render(bg, ds.x, ds.y);
                    esp::render_aim_fov(bg, ds.x, ds.y);
                    esp::render_obstruction_debug(bg, ds.x, ds.y);
                }
            }
            esp::render_debug(ImGui::GetForegroundDrawList());
        }

        Drawing::draw();

        ImGui::EndFrame();
        if (Drawing::is_active())
            SetWindowLong(hwnd, GWL_EXSTYLE, WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TOOLWINDOW);
        else
            SetWindowLong(hwnd, GWL_EXSTYLE, WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_LAYERED | WS_EX_TOOLWINDOW);

        // OBS Bypass: exclude overlay from screen capture (OBS, Game Bar, etc.)
        SetWindowDisplayAffinity(hwnd, Drawing::b_obs_bypass ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE);

        ImGui::Render();
        if (!pMainRenderTargetView)
        {
            Sleep(10);
            QueryPerformanceCounter(&frameStart);
            continue;
        }
        const float clear_color_with_alpha[4] = { clear_color.x * clear_color.w, clear_color.y * clear_color.w, clear_color.z * clear_color.w, clear_color.w };
        pd3dDeviceContext->OMSetRenderTargets(1, &pMainRenderTargetView, nullptr);
        pd3dDeviceContext->ClearRenderTargetView(pMainRenderTargetView, clear_color_with_alpha);
        {
            static std::vector<glow_vertex> s_glow_tris;
            static std::vector<std::pair<std::vector<glow_vertex>, float>> s_kill_fade_glow;
            esp::get_hitbox_glow_triangles(s_glow_tris);
            esp::get_kill_fade_glow_batches(s_kill_fade_glow);
            ImVec2 ds = ImGui::GetIO().DisplaySize;
            int width = (int)ds.x, height = (int)ds.y;
            float glow_top[4] = { esp::g_esp_glow_color[0], esp::g_esp_glow_color[1], esp::g_esp_glow_color[2], esp::g_esp_glow_color[3] };
            float glow_bottom[4] = { esp::g_esp_glow_color_bottom[0], esp::g_esp_glow_color_bottom[1], esp::g_esp_glow_color_bottom[2], esp::g_esp_glow_color_bottom[3] };
            const bool glow_grad_anim = esp::g_esp_glow_gradient_anim_left || esp::g_esp_glow_gradient_anim_right;
            if (glow_grad_anim)
            {
                const float period_sec = 3.5f;
                float ang = (float)ImGui::GetTime() * (6.28318530718f / period_sec);
                if (esp::g_esp_glow_gradient_anim_right && !esp::g_esp_glow_gradient_anim_left) ang = -ang;
                const float wave = 0.5f + 0.5f * sinf(ang);
                float top_tmp[4], btm_tmp[4];
                for (int i = 0; i < 4; ++i)
                {
                    top_tmp[i] = glow_top[i] + (glow_bottom[i] - glow_top[i]) * wave;
                    btm_tmp[i] = glow_bottom[i] + (glow_top[i] - glow_bottom[i]) * wave;
                }
                for (int i = 0; i < 4; ++i) { glow_top[i] = top_tmp[i]; glow_bottom[i] = btm_tmp[i]; }
            }
            float a_base = glow_top[3];
            if (!s_glow_tris.empty() && esp::g_esp_hitbox_glow && width > 0 && height > 0)
            {
                glow_shader::render(pd3dDeviceContext, s_glow_tris, width, height,
                    glow_top[0], glow_top[1], glow_top[2], glow_top[3],
                    glow_bottom[0], glow_bottom[1], glow_bottom[2], glow_bottom[3],
                    esp::g_esp_glow_radius);
                glow_shader::draw_to_render_target(pd3dDeviceContext, pMainRenderTargetView, width, height);
            }
            for (const auto& batch : s_kill_fade_glow)
            {
                if (batch.first.empty() || batch.second <= 0.01f) continue;
                float a = a_base * batch.second;
                if (a <= 0.01f) continue;
                glow_shader::render(pd3dDeviceContext, batch.first, width, height,
                    glow_top[0], glow_top[1], glow_top[2], a,
                    glow_bottom[0], glow_bottom[1], glow_bottom[2], glow_bottom[3] * batch.second,
                    esp::g_esp_glow_radius);
                glow_shader::draw_to_render_target(pd3dDeviceContext, pMainRenderTargetView, width, height);
            }
        }
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());

        const HRESULT presentResult = pSwapChain->Present(1, 0);
        if (traceFrame)
            Console::LogDiagnostic("UI::Render frame %u Present after: hr=0x%08lX", diagnosticFrame,
                static_cast<DWORD>(presentResult));

        // Frame rate limiter
        LARGE_INTEGER frameEnd = {};
        QueryPerformanceCounter(&frameEnd);
        double elapsedMs = (double)(frameEnd.QuadPart - frameStart.QuadPart) * 1000.0 / (double)perfFreq.QuadPart;
        double sleepMs = kTargetFrameMs - elapsedMs;
        if (sleepMs > 0.5)
            Sleep((DWORD)(sleepMs));
        else if (elapsedMs < kTargetFrameMs * 1.5)
            Sleep(1);
        QueryPerformanceCounter(&frameStart);
    }

    bInit = false;

    kill_sound::shutdown();
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    CleanupDeviceD3D();
    ::DestroyWindow(hwnd);
    ::UnregisterClass(wc.lpszClassName, wc.hInstance);

#ifdef _WINDLL
    CreateThread(nullptr, NULL, (LPTHREAD_START_ROUTINE)FreeLibrary, hCurrentModule, NULL, nullptr);
#else
    TerminateProcess(GetModuleHandleA(nullptr), 0);
#endif
}
catch (const std::exception& error)
{
    Console::LogDiagnostic("UI::Render caught std::exception: thread_id=0x%08lX what=%s", GetCurrentThreadId(), error.what());
    throw;
}
catch (...)
{
    Console::LogDiagnostic("UI::Render caught non-std C++ exception: thread_id=0x%08lX", GetCurrentThreadId());
    throw;
}

static const char* const TARGET_PROCESS_NAME = "HD-Player.exe";
static RECT s_wndRect = { 0 };

static BOOL IsProcessHDPlayer(DWORD procID)
{
    if (procID == 0) return FALSE;
    char procName[125] = { 0 };
    UI::GetProcessName(procName, procID);
    return _stricmp(procName, TARGET_PROCESS_NAME) == 0;
}

static BOOL CALLBACK EnumChildWindowsProc(HWND hwnd, LPARAM lParam)
{
    std::vector<HWND>* windows = reinterpret_cast<std::vector<HWND>*>(lParam);
    DWORD processId = 0;
    GetWindowThreadProcessId(hwnd, &processId);
    if (processId == 0) return TRUE;
    if (!IsProcessHDPlayer(processId)) return TRUE;
    windows->push_back(hwnd);
    return TRUE;
}

BOOL CALLBACK UI::EnumWind(const HWND hWindow, const LPARAM lParam)
{
    std::vector<HWND>* windows = reinterpret_cast<std::vector<HWND>*>(lParam);
    EnumChildWindows(hWindow, EnumChildWindowsProc, lParam);
    return TRUE;
}

void UI::GetWindow()
{
    std::vector<HWND> windows;
    EnumWindows(EnumWind, reinterpret_cast<LPARAM>(&windows));
    if (!windows.empty())
        SetTargetWindow(windows[0]);
}

void UI::UpdWindowInfo()
{
    if (hTargetWindow == nullptr || !IsWindow(hTargetWindow))
        GetWindow();
    if (hTargetWindow != nullptr && IsWindow(hTargetWindow))
        GetWindowRect(hTargetWindow, &s_wndRect);
}

RECT UI::GetOverlayRect()
{
    RECT r = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    if (hTargetWindow != nullptr && IsWindow(hTargetWindow))
        r = s_wndRect;
    return r;
}

void UI::MoveWindow(const HWND hCurrentProcessWindow)
{
    if (hTargetWindow == nullptr) return;
    RECT rect;
    GetWindowRect(hTargetWindow, &rect);
    int width = rect.right - rect.left;
    int height = rect.bottom - rect.top;
    SetWindowPos(hCurrentProcessWindow, HWND_TOPMOST, rect.left, rect.top, width, height, SWP_NOACTIVATE);
}

BOOL UI::IsWindowFocus(const HWND hCurrentProcessWindow)
{
    const HWND hForeground = GetForegroundWindow();
    if (!hForeground)
        return FALSE;

    DWORD fgPid = 0;
    GetWindowThreadProcessId(hForeground, &fgPid);
    char fgProcName[125] = { 0 };
    GetProcessName(fgProcName, fgPid);
    if (_stricmp(fgProcName, TARGET_PROCESS_NAME) != 0)
    {
        SetWindowLong(hCurrentProcessWindow, GWL_EXSTYLE, WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_LAYERED | WS_EX_TOOLWINDOW);
        return FALSE;
    }
    return TRUE;
}

BOOL UI::IsWindowTargeted()
{
    return bTargetSet;
}

/**
    @brief : Function that clear the current window list and enumerate all windows.
    @param vWindowList : pointer of the WindowItem vector.
**/
void UI::GetAllWindow(std::vector<WindowItem>* vWindowList)
{
    vWindowList->clear();
    EnumWindows(EnumAllWind, (LPARAM)vWindowList);
}

/**
    @brief : Callback function that retrive all the valid window and get processname, pid and window title.
             (https://learn.microsoft.com/fr-fr/windows/win32/api/winuser/nf-winuser-enumwindows)
**/
BOOL CALLBACK UI::EnumAllWind(const HWND hWindow, const LPARAM lPrams)
{
    if (!IsWindowValid(hWindow))
        return TRUE;

    WindowItem CurrentWindowItem = { hWindow, 0, 0 };
    DWORD procID;

    GetWindowTextA(hWindow, CurrentWindowItem.CurrentWindowTitle, sizeof(CurrentWindowItem.CurrentWindowTitle));

    if (strlen(CurrentWindowItem.CurrentWindowTitle) == 0)
        return TRUE;

    GetWindowThreadProcessId(hWindow, &procID);
    GetProcessName(CurrentWindowItem.CurrentProcessName, procID);

    const auto vWindowList = (std::vector<WindowItem>*)lPrams;

    vWindowList->push_back(CurrentWindowItem);

    return TRUE;
}


/**
    @brief : Function that retrieve the process name from the PID.
    @param lpProcessName : pointer to the string that store the process name.
    @param dPID : PID of the process.
**/
void UI::GetProcessName(const LPSTR lpProcessName, const DWORD dPID)
{
    char lpCurrentProcessName[125];

    PROCESSENTRY32 ProcList{};
    ProcList.dwSize = sizeof(ProcList);

    const HANDLE hProcList = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hProcList == INVALID_HANDLE_VALUE)
        return;

    if (!Process32First(hProcList, &ProcList))
        return;


    if (ProcList.th32ProcessID == dPID)
    {
        wcstombs_s(nullptr, lpCurrentProcessName, ProcList.szExeFile, sizeof(lpCurrentProcessName));
        strncpy_s(lpProcessName, sizeof(lpCurrentProcessName), lpCurrentProcessName, sizeof(lpCurrentProcessName));
        return;
    }

    while (Process32Next(hProcList, &ProcList))
    {
        if (ProcList.th32ProcessID == dPID)
        {
            wcstombs_s(nullptr, lpCurrentProcessName, ProcList.szExeFile, sizeof(lpCurrentProcessName));
            strncpy_s(lpProcessName, sizeof(lpCurrentProcessName), lpCurrentProcessName, sizeof(lpCurrentProcessName));
            return;
        }
    }
}

/**
    @brief : Function that check if a window is valid.
    @param  hCurrentWindow : window to be tested.
    @retval : TRUE if the window is valid else FALSE.
**/
BOOL UI::IsWindowValid(const HWND hCurrentWindow)
{
    DWORD styles, ex_styles;
    RECT rect;

    if (!IsWindowVisible(hCurrentWindow) ||
        (IsIconic(hCurrentWindow) || IsWindowCloaked(hCurrentWindow)))
        return FALSE;

    GetClientRect(hCurrentWindow, &rect);
    styles = (DWORD)GetWindowLongPtr(hCurrentWindow, GWL_STYLE);
    ex_styles = (DWORD)GetWindowLongPtr(hCurrentWindow, GWL_EXSTYLE);

    if (ex_styles & WS_EX_TOOLWINDOW)
        return FALSE;
    if (styles & WS_CHILD)
        return FALSE;
    if (rect.bottom == 0 || rect.right == 0)
        return FALSE;

    return TRUE;
}

/**
    @brief : Function that check if a window is cloacked.
    @param  hCurrentWindow : window to be tested.
    @retval : TRUE if the window is cloacked else FALSE.
**/
BOOL UI::IsWindowCloaked(const HWND hCurrentWindow)
{
    DWORD cloaked;
    const HRESULT hr = DwmGetWindowAttribute(hCurrentWindow, DWMWA_CLOAKED, &cloaked,
        sizeof(cloaked));
    return SUCCEEDED(hr) && cloaked;
}

void UI::SetTargetWindow(const HWND hWindow)
{
    hTargetWindow = hWindow;
    SetForegroundWindow(hTargetWindow);
    GetWindowThreadProcessId(hTargetWindow, &dTargetPID);
    bTargetSet = TRUE;
}

/**
    @brief : Function that look if the targeted window has been closed.
    @retval : TRUE if the function is still up else FALSE.
**/
BOOL UI::IsWindowAlive()
{
    DWORD dCurrentPID;

    if (hTargetWindow == nullptr)
        return FALSE;

    if (!IsWindow(hTargetWindow))
        return FALSE;

    GetWindowThreadProcessId(hTargetWindow, &dCurrentPID);

    if (dCurrentPID != dTargetPID)
        return FALSE;

    return TRUE;
}
