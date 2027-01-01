#ifndef MENU_H
#define MENU_H

#include "includes.h"
#include "overlay.h"

struct ImFont;
struct ImGuiIO;
struct ID3D11Device;
struct ID3D11DeviceContext;

extern ImFont* g_menu_icon_font;  // icomoon font, 'k' = keyboard icon

// New menu (purchased UI): init once after ImGui/D3D init, then call from Drawing::draw()
void NewMenu_Initialize(ImGuiIO& io, ID3D11Device* device, ID3D11DeviceContext* ctx);
void NewMenu_Render();

class Drawing
{
private:
	static ImVec2 v_window_size;
	static LPCSTR lp_window_name;
	static ImGuiWindowFlags window_flags;
	static bool b_draw;
	static UI::WindowItem lp_selected_window;
	static int m_i_current_tab;
	static bool style_inited;
	static void init_style_once();

	static void tab_visuals();
	static void tab_world();
	static void tab_aim();
	static void tab_misc();
	static void tab_config();

public:
	static bool b_obs_bypass;

	static bool is_active();
	static void draw();
	static void* get_memory();
	static size_t get_unity_base();
	static const char* get_init_status();
	static void try_auto_init_esp_once();
};

#endif
