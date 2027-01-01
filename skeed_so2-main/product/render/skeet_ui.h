#pragma once
// gamesense/skeet look (after loohvh/skeet-menu-) rebuilt on our ImGui 1.91.
#include "imgui.h"

namespace skeet
{
	extern ImFont* font_main;  // verdana 12
	extern ImFont* font_bold;  // verdana bold 11
	extern ImU32 accent;       // menu theme colour

	enum class Icon { Aim, Visuals, World, Misc, Config };

	void load_fonts(ImGuiIO& io);

	// Window: 660x560, frame + dither background + rainbow bar. bg_tex may be 0.
	bool begin_window(const char* id, bool* open, ImTextureID bg_tex);
	void end_window();

	// Left tab column (75px). Call tab() for each entry between begin_tabs/end_tabs.
	void begin_tabs(int count);
	bool tab(Icon icon, bool selected);
	void end_tabs();

	// Content area right of the tabs; group boxes are placed by column (0 left, 1 right) and y/height.
	void begin_content();
	void end_content();
	bool begin_group(const char* title, int column, float y, float height, float width_override = 0.f);
	void end_group();

	bool checkbox(const char* label, bool* v);
	bool color(const char* id, float* col, bool alpha = true); // right-aligned swatch on the previous line
	bool slider_float(const char* label, float* v, float v_min, float v_max, const char* fmt = "%.0f");
	bool slider_int(const char* label, int* v, int v_min, int v_max, const char* fmt = "%d");
	bool combo(const char* label, int* current, const char* const items[], int count);
	bool button(const char* label, float width = 0.f);
	// Keybind box at the right of the previous row: click, then press any key / mouse button (Esc clears).
	bool keybind(const char* id, int* vk);
	void label(const char* text, bool disabled = false);
	void spacing(float px);
}
