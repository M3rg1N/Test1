#pragma once

#include "backend/imgui/imgui.h"
#include "backend/imgui/imgui_internal.h"
#include "backend/imgui/imgui_impl_dx11.h"
#include "backend/imgui/imgui_impl_win32.h"
#include "backend/imgui/imgui_freetype.h"

#include "getero/src/core.hpp"
#include "getero/src/graphics/graphics.hpp"
#include "getero/src/alice/ui/ui.hpp"
#include "getero/src/alice/fonts/fonts.hpp"
#include "getero/src/alice/ui/alerts/alerts.hpp"
#include "getero/src/alice/ui/widgets/widgets.hpp"
#include "getero/src/alice/ui/themes/themes.hpp"

#include "features/cheat/esp.h"
#include "render/settings_menu.h"
#include "render/menu.h"
#include "render/configs.h"

#include <d3d11.h>
#pragma comment(lib, "d3d11.lib")

inline static ID3D11Device* g_pd3dDevice = nullptr;
inline static ID3D11DeviceContext* g_pd3dDeviceContext = nullptr;
inline static IDXGISwapChain* g_pSwapChain = nullptr;
inline static bool g_SwapChainOccluded = false;
inline static UINT g_ResizeWidth = 0, g_ResizeHeight = 0;
inline static ID3D11RenderTargetView* g_mainRenderTargetView = nullptr;
void CreateRenderTarget();
void CleanupRenderTarget();

void GeteroMenu_Initialize(ImGuiIO& io, ID3D11Device* device, ID3D11DeviceContext* ctx);
void GeteroMenu_Render();
bool GeteroMenu_IsOpen();

bool CreateDeviceD3D(HWND hWnd);
void CleanupDeviceD3D();
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
LRESULT WINAPI WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
