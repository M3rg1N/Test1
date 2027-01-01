// getero.cc loader: skeet-style window, injects product.dll into HD-Player.exe via LoadLibraryW.
#include <windows.h>
#include <winternl.h>
#include <tlhelp32.h>
#include <d3d11.h>
#include <string>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include "../diagnostics/product_log.h"
#include "imgui.h"
#include "imgui_internal.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"

#pragma comment(lib, "d3d11.lib")

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

static constexpr int kW = 380, kH = 230;
static constexpr const wchar_t* kTarget = L"HD-Player.exe";
static constexpr const wchar_t* kDll = L"product.dll";

static ID3D11Device* g_dev;
static ID3D11DeviceContext* g_ctx;
static IDXGISwapChain* g_swap;
static ID3D11RenderTargetView* g_rtv;

static std::string g_status = "waiting";
static ImU32 g_status_col = IM_COL32(160, 160, 160, 255);

static DWORD find_process(const wchar_t* name)
{
    DWORD pid = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe{ sizeof(pe) };
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe))
        if (!_wcsicmp(pe.szExeFile, name)) { pid = pe.th32ProcessID; break; }
    CloseHandle(snap);
    return pid;
}

static bool module_loaded(DWORD pid, const wchar_t* name)
{
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, pid);
    if (snap == INVALID_HANDLE_VALUE) return false;
    MODULEENTRY32W me{ sizeof(me) };
    bool found = false;
    for (BOOL ok = Module32FirstW(snap, &me); ok; ok = Module32NextW(snap, &me))
        if (!_wcsicmp(me.szModule, name)) { found = true; break; }
    CloseHandle(snap);
    return found;
}

static std::wstring dll_path()
{
    wchar_t buf[MAX_PATH];
    GetModuleFileNameW(nullptr, buf, MAX_PATH);
    std::wstring dir(buf);
    dir = dir.substr(0, dir.find_last_of(L"\\/") + 1);
    return dir + kDll;
}

static void set_status(const char* s, ImU32 c) { g_status = s; g_status_col = c; }

static void append_loader_log(const char* format, ...)
{
    const DWORD lastError = GetLastError();
    char status[256];
    va_list args;
    va_start(args, format);
    const int statusSize = std::vsnprintf(status, sizeof(status), format, args);
    va_end(args);

    SYSTEMTIME now{};
    GetLocalTime(&now);
    if (statusSize >= 0) {
        char line[320];
        std::snprintf(line, sizeof(line),
            "[%04u-%02u-%02u %02u:%02u:%02u] loader: %s\r\n",
            unsigned(now.wYear), unsigned(now.wMonth), unsigned(now.wDay),
            unsigned(now.wHour), unsigned(now.wMinute), unsigned(now.wSecond), status);
        ProductLog::Write(line);
    }
    SetLastError(lastError);
}

typedef NTSTATUS(NTAPI* pNtCreateThreadEx)(
    PHANDLE ThreadHandle,
    ACCESS_MASK DesiredAccess,
    POBJECT_ATTRIBUTES ObjectAttributes,
    HANDLE ProcessHandle,
    PVOID StartRoutine,
    PVOID Argument,
    ULONG CreateFlags,
    SIZE_T ZeroBits,
    SIZE_T StackSize,
    SIZE_T MaximumStackSize,
    PVOID AttributeList);

static void inject()
{
    std::wstring path = dll_path();
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) { set_status("product.dll not found next to loader", IM_COL32(230, 80, 80, 255)); return; }

    DWORD pid = find_process(kTarget);
    if (!pid) { set_status("HD-Player.exe not running", IM_COL32(230, 80, 80, 255)); return; }
    if (module_loaded(pid, kDll)) { set_status("already injected", IM_COL32(230, 190, 80, 255)); return; }

    HANDLE proc = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
    if (!proc) {
        char buf[96];
        snprintf(buf, sizeof(buf), "OpenProcess failed (run as admin): %lu", GetLastError());
        set_status(buf, IM_COL32(230, 80, 80, 255));
        return;
    }

    size_t bytes = (path.size() + 1) * sizeof(wchar_t);
    void* remote = VirtualAllocEx(proc, nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    bool ok = remote && WriteProcessMemory(proc, remote, path.c_str(), bytes, nullptr);
    if (!ok) {
        char buf[96];
        snprintf(buf, sizeof(buf), "WriteProcessMemory failed: %lu", GetLastError());
        if (remote) {
            append_loader_log("VirtualFreeEx before: cleanup after WriteProcessMemory failure");
            const BOOL freed = VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
            const DWORD freeError = GetLastError();
            append_loader_log("VirtualFreeEx after: ok=%d last_error=%lu", freed, freeError);
        }
        CloseHandle(proc);
        set_status(buf, IM_COL32(230, 80, 80, 255));
        return;
    }

    auto ll = (LPTHREAD_START_ROUTINE)GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "LoadLibraryW");
    HANDLE th = nullptr;

    // Try NtCreateThreadEx first
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    auto ntCreate = ntdll ? (pNtCreateThreadEx)GetProcAddress(ntdll, "NtCreateThreadEx") : nullptr;
    if (ntCreate) {
        NTSTATUS st = ntCreate(&th, THREAD_ALL_ACCESS, nullptr, proc, ll, remote, 0, 0, 0, 0, nullptr);
        if (st != 0 || !th) {
            char buf[96];
            snprintf(buf, sizeof(buf), "NtCreateThreadEx failed: 0x%08X", (unsigned)st);
            set_status(buf, IM_COL32(230, 80, 80, 255));
            th = nullptr;
        }
    }

    // Fallback to CreateRemoteThread
    if (!th) {
        th = CreateRemoteThread(proc, nullptr, 0, ll, remote, 0, nullptr);
        if (!th) {
            char buf[96];
            snprintf(buf, sizeof(buf), "CreateRemoteThread failed: %lu", GetLastError());
            set_status(buf, IM_COL32(230, 80, 80, 255));
        }
    }

    DWORD code = 0;
    if (th) {
        append_loader_log("WaitForSingleObject before: timeout_ms=10000");
        const DWORD wait = WaitForSingleObject(th, 10000);
        const DWORD waitError = GetLastError();
        append_loader_log("WaitForSingleObject after: result=0x%08lX last_error=%lu", wait, waitError);

        append_loader_log("GetExitCodeThread before");
        const BOOL gotExitCode = GetExitCodeThread(th, &code);
        const DWORD exitCodeError = GetLastError();
        append_loader_log("GetExitCodeThread after: ok=%d exit_code=0x%08lX last_error=%lu", gotExitCode, code, exitCodeError);
        CloseHandle(th);
    }
    if (remote) {
        append_loader_log("VirtualFreeEx before");
        const BOOL freed = VirtualFreeEx(proc, remote, 0, MEM_RELEASE);
        const DWORD freeError = GetLastError();
        append_loader_log("VirtualFreeEx after: ok=%d last_error=%lu", freed, freeError);
    }
    CloseHandle(proc);

    if (th) {
        if (!code) set_status("LoadLibrary failed in target", IM_COL32(230, 80, 80, 255));
        else set_status("injected", IM_COL32(150, 200, 60, 255));
    }
}

static void create_rtv()
{
    ID3D11Texture2D* bb = nullptr;
    g_swap->GetBuffer(0, IID_PPV_ARGS(&bb));
    g_dev->CreateRenderTargetView(bb, nullptr, &g_rtv);
    bb->Release();
}

static bool create_device(HWND hwnd)
{
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
    D3D_FEATURE_LEVEL fl;
    const D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0 };
    if (FAILED(D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2,
        D3D11_SDK_VERSION, &sd, &g_swap, &g_dev, &fl, &g_ctx)))
        return false;
    create_rtv();
    return true;
}

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wp, lp)) return true;
    switch (msg)
    {
    case WM_NCHITTEST:
    {
        POINT p{ (short)LOWORD(lp), (short)HIWORD(lp) };
        ScreenToClient(hwnd, &p);
        if (p.y < 30 && p.x < kW - 30) return HTCAPTION; // drag by title strip
        break;
    }
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

// skeet-style frame: layered dark borders + rainbow line on top
static void draw_frame(ImDrawList* dl)
{
    const ImVec2 a(0, 0), b((float)kW, (float)kH);
    dl->AddRectFilled(a, b, IM_COL32(10, 10, 10, 255));
    dl->AddRect(a, b, IM_COL32(0, 0, 0, 255));
    dl->AddRect(a + ImVec2(1, 1), b - ImVec2(1, 1), IM_COL32(60, 60, 60, 255));
    dl->AddRectFilled(a + ImVec2(2, 2), b - ImVec2(2, 2), IM_COL32(40, 40, 40, 255));
    dl->AddRect(a + ImVec2(5, 5), b - ImVec2(5, 5), IM_COL32(60, 60, 60, 255));
    dl->AddRectFilled(a + ImVec2(6, 6), b - ImVec2(6, 6), IM_COL32(23, 23, 23, 255));

    const float x0 = 7, x1 = kW - 7.f, mid = (x0 + x1) * 0.5f, y = 7;
    dl->AddRectFilledMultiColor({ x0, y }, { mid, y + 2 }, IM_COL32(55, 177, 218, 255), IM_COL32(201, 84, 192, 255), IM_COL32(201, 84, 192, 255), IM_COL32(55, 177, 218, 255));
    dl->AddRectFilledMultiColor({ mid, y }, { x1, y + 2 }, IM_COL32(201, 84, 192, 255), IM_COL32(204, 227, 54, 255), IM_COL32(204, 227, 54, 255), IM_COL32(201, 84, 192, 255));
    dl->AddLine({ x0, y + 2 }, { x1, y + 2 }, IM_COL32(0, 0, 0, 160));
}

static bool skeet_button(const char* label, ImVec2 size)
{
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    ImVec2 p = ImGui::GetCursorScreenPos();
    bool pressed = ImGui::InvisibleButton(label, size);
    bool hov = ImGui::IsItemHovered(), held = ImGui::IsItemActive();
    ImDrawList* dl = w->DrawList;
    dl->AddRect(p, p + size, IM_COL32(0, 0, 0, 255));
    int top = held ? 30 : hov ? 45 : 35, bot = held ? 35 : hov ? 30 : 25;
    dl->AddRectFilledMultiColor(p + ImVec2(1, 1), p + size - ImVec2(1, 1),
        IM_COL32(top, top, top, 255), IM_COL32(top, top, top, 255), IM_COL32(bot, bot, bot, 255), IM_COL32(bot, bot, bot, 255));
    dl->AddRect(p + ImVec2(1, 1), p + size - ImVec2(1, 1), IM_COL32(50, 50, 50, 255));
    ImVec2 ts = ImGui::CalcTextSize(label);
    dl->AddText(p + (size - ts) * 0.5f, hov ? IM_COL32(230, 230, 230, 255) : IM_COL32(200, 200, 200, 255), label);
    return pressed;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR, int)
{
    ProductLog::Initialize(nullptr);
    WNDCLASSEXW wc{ sizeof(wc), CS_CLASSDC, wnd_proc, 0, 0, inst, nullptr, LoadCursorW(nullptr, IDC_ARROW), nullptr, nullptr, L"getero_loader", nullptr };
    RegisterClassExW(&wc);
    int sx = (GetSystemMetrics(SM_CXSCREEN) - kW) / 2, sy = (GetSystemMetrics(SM_CYSCREEN) - kH) / 2;
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"getero.cc", WS_POPUP, sx, sy, kW, kH, nullptr, nullptr, inst, nullptr);
    if (!create_device(hwnd)) return 1;
    ShowWindow(hwnd, SW_SHOW);

    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    ImFont* font = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\verdana.ttf", 12.f);
    ImFont* big = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\verdanab.ttf", 15.f);
    if (!font) font = io.Fonts->AddFontDefault();
    if (!big) big = font;
    ImGui_ImplWin32_Init(hwnd);
    ImGui_ImplDX11_Init(g_dev, g_ctx);

    for (bool run = true; run;)
    {
        MSG m;
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&m); DispatchMessageW(&m);
            if (m.message == WM_QUIT) run = false;
        }
        if (!run) break;

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        ImGui::SetNextWindowPos({ 0, 0 });
        ImGui::SetNextWindowSize({ (float)kW, (float)kH });
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, 0);
        ImGui::Begin("##loader", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBackground);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        draw_frame(dl);

        // title
        ImGui::PushFont(big);
        dl->AddText({ 20, 20 }, IM_COL32(220, 220, 220, 255), "getero");
        float aw = ImGui::CalcTextSize("getero").x;
        dl->AddText({ 20 + aw, 20 }, IM_COL32(150, 200, 60, 255), ".cc");
        ImGui::PopFont();

        // close button
        ImGui::SetCursorScreenPos({ kW - 28.f, 14 });
        if (ImGui::InvisibleButton("##close", { 16, 16 })) PostQuitMessage(0);
        dl->AddText({ kW - 24.f, 15 }, ImGui::IsItemHovered() ? IM_COL32(230, 80, 80, 255) : IM_COL32(120, 120, 120, 255), "x");

        // info group box
        const ImVec2 g0(20, 50), g1(kW - 20.f, 150);
        dl->AddRect(g0, g1, IM_COL32(0, 0, 0, 255));
        dl->AddRectFilled(g0 + ImVec2(1, 1), g1 - ImVec2(1, 1), IM_COL32(17, 17, 17, 255));
        dl->AddRect(g0 + ImVec2(1, 1), g1 - ImVec2(1, 1), IM_COL32(45, 45, 45, 255));
        dl->AddText({ g0.x + 10, g0.y - 7 }, IM_COL32(210, 210, 210, 255), "standoff 2");

        static float last_poll = -10.f;
        static bool running = false;
        if (ImGui::GetTime() - last_poll > 1.0) { running = find_process(kTarget) != 0; last_poll = (float)ImGui::GetTime(); }

        auto row = [&](float y, const char* k, const char* v, ImU32 c)
        {
            dl->AddText({ g0.x + 14, y }, IM_COL32(150, 150, 150, 255), k);
            dl->AddText({ g0.x + 120, y }, c, v);
        };
        row(g0.y + 16, "version", "1.0.0", IM_COL32(210, 210, 210, 255));
        row(g0.y + 36, "process", running ? "HD-Player.exe found" : "HD-Player.exe not found",
            running ? IM_COL32(150, 200, 60, 255) : IM_COL32(230, 80, 80, 255));
        row(g0.y + 56, "dll", GetFileAttributesW(dll_path().c_str()) != INVALID_FILE_ATTRIBUTES ? "product.dll" : "missing",
            IM_COL32(210, 210, 210, 255));
        row(g0.y + 76, "status", g_status.c_str(), g_status_col);

        ImGui::SetCursorScreenPos({ 20, 165 });
        if (skeet_button("load", { kW - 40.f, 26 })) {
            append_loader_log("load clicked");
            inject();
            append_loader_log("%s", g_status.c_str());
        }

        dl->AddText({ 20, kH - 26.f }, IM_COL32(80, 80, 80, 255), "build " __DATE__);

        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();

        ImGui::Render();
        const float clear[4] = { 0, 0, 0, 1 };
        g_ctx->OMSetRenderTargets(1, &g_rtv, nullptr);
        g_ctx->ClearRenderTargetView(g_rtv, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        g_swap->Present(1, 0);
    }

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
    if (g_rtv) g_rtv->Release();
    if (g_swap) g_swap->Release();
    if (g_ctx) g_ctx->Release();
    if (g_dev) g_dev->Release();
    DestroyWindow(hwnd);
    return 0;
}
