#define IMGUI_DEFINE_MATH_OPERATORS
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include "skeet_ui.h"
#include "imgui_internal.h"
#include <cmath>
#include <cstdio>

// Colours and metrics sampled from a render of loohvh/skeet-menu- (gamesense look).
namespace skeet
{
	ImFont* font_main = nullptr;
	ImFont* font_bold = nullptr;
	ImU32 accent = IM_COL32(149, 199, 59, 255);

	static constexpr float kW = 660.f, kH = 560.f;
	static constexpr float kInner = 6.f;          // frame thickness
	static constexpr float kTabW = 75.f, kTabH = 75.f, kTabTop = 14.f;
	static constexpr float kGroupW = 258.f;
	static const ImU32 kText = IM_COL32(191, 191, 191, 255);
	static const ImU32 kTextDim = IM_COL32(110, 110, 110, 255);
	static const ImU32 kTitle = IM_COL32(205, 205, 205, 255);
	static const ImU32 kBorderDark = IM_COL32(10, 10, 10, 255);
	static const ImU32 kBorderLight = IM_COL32(48, 48, 48, 255);
	static const ImU32 kGroupBg = IM_COL32(17, 17, 17, 255);
	static const ImU32 kTabBg = IM_COL32(12, 12, 12, 255);

	static ImTextureID s_bg = 0;
	static ImVec2 s_inner_min, s_inner_max;       // dithered area
	static ImVec2 s_content_min;                  // right of the tab column
	static ImDrawList* s_win_dl = nullptr;
	static int s_tab_index = 0;
	static ImVec2 s_group_inner_min, s_group_inner_max;

	static ImU32 darken(ImU32 c, float k)
	{
		ImVec4 v = ImGui::ColorConvertU32ToFloat4(c);
		return ImGui::ColorConvertFloat4ToU32(ImVec4(v.x * k, v.y * k, v.z * k, v.w));
	}

	void load_fonts(ImGuiIO& io)
	{
		ImFontConfig cfg;
		cfg.OversampleH = cfg.OversampleV = 1;
		cfg.PixelSnapH = true;
		font_main = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\verdana.ttf", 12.f, &cfg, io.Fonts->GetGlyphRangesCyrillic());
		font_bold = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\verdanab.ttf", 11.f, &cfg, io.Fonts->GetGlyphRangesCyrillic());
		if (!font_main) font_main = io.Fonts->AddFontDefault();
		if (!font_bold) font_bold = font_main;
	}

	// Draws a piece of the dither texture so it lines up with the window background.
	static void draw_bg(ImDrawList* dl, ImVec2 a, ImVec2 b)
	{
		if (!s_bg) { dl->AddRectFilled(a, b, IM_COL32(17, 17, 17, 255)); return; }
		ImVec2 sz = s_inner_max - s_inner_min;
		ImVec2 uv0 = (a - s_inner_min) / sz, uv1 = (b - s_inner_min) / sz;
		dl->AddImage(s_bg, a, b, uv0, uv1);
	}

	// Always draw with the menu font explicitly: the overlay's current font is a tiny pixel font.
	static void txt(ImDrawList* dl, ImVec2 p, ImU32 col, const char* t, const char* end = nullptr)
	{
		dl->AddText(font_main, font_main->FontSize, p, col, t, end);
	}

	static void text_shadow(ImDrawList* dl, ImFont* f, ImVec2 p, ImU32 col, const char* t)
	{
		dl->AddText(f, f->FontSize, p + ImVec2(1, 1), IM_COL32(0, 0, 0, 200), t);
		dl->AddText(f, f->FontSize, p, col, t);
	}

	bool begin_window(const char* id, bool* open, ImTextureID bg_tex)
	{
		s_bg = bg_tex;
		ImGui::SetNextWindowSize(ImVec2(kW, kH));
		if (!(GImGui->NextWindowData.HasFlags & ImGuiNextWindowDataFlags_HasPos))
			ImGui::SetNextWindowPos(ImVec2(200, 120), ImGuiCond_FirstUseEver);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
		ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
		bool shown = ImGui::Begin(id, open, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollWithMouse);
		ImGui::PopStyleVar(3);
		if (font_main) ImGui::PushFont(font_main);

		ImDrawList* dl = ImGui::GetWindowDrawList();
		s_win_dl = dl;
		ImVec2 p = ImGui::GetWindowPos();
		const ImU32 frame[6] = { IM_COL32(10, 10, 10, 255), IM_COL32(60, 60, 60, 255), IM_COL32(40, 40, 40, 255),
			IM_COL32(40, 40, 40, 255), IM_COL32(40, 40, 40, 255), IM_COL32(60, 60, 60, 255) };
		dl->AddRectFilled(p, p + ImVec2(kW, kH), frame[2]);
		for (int i = 0; i < 6; i++)
			dl->AddRect(p + ImVec2((float)i, (float)i), p + ImVec2(kW - i, kH - i), frame[i]);
		s_inner_min = p + ImVec2(kInner, kInner);
		s_inner_max = p + ImVec2(kW - kInner, kH - kInner);
		draw_bg(dl, s_inner_min, s_inner_max);

		// gamesense rainbow line
		const float x0 = s_inner_min.x, x1 = s_inner_max.x, mid = (x0 + x1) * 0.5f, y = s_inner_min.y;
		dl->AddRectFilled(ImVec2(x0, y), ImVec2(x1, y + 4), kTabBg);
		dl->AddRectFilledMultiColor(ImVec2(x0 + 1, y + 1), ImVec2(mid, y + 3), IM_COL32(55, 177, 218, 255), IM_COL32(201, 84, 192, 255), IM_COL32(201, 84, 192, 255), IM_COL32(55, 177, 218, 255));
		dl->AddRectFilledMultiColor(ImVec2(mid, y + 1), ImVec2(x1 - 1, y + 3), IM_COL32(201, 84, 192, 255), IM_COL32(204, 227, 54, 255), IM_COL32(204, 227, 54, 255), IM_COL32(201, 84, 192, 255));
		dl->AddRectFilled(ImVec2(x0 + 1, y + 2), ImVec2(x1 - 1, y + 3), IM_COL32(0, 0, 0, 110));
		return shown;
	}

	void end_window()
	{
		if (font_main) ImGui::PopFont();
		ImGui::End();
	}

	void begin_tabs(int count)
	{
		(void)count;
		s_tab_index = 0;
		ImDrawList* dl = s_win_dl;
		ImVec2 a(s_inner_min.x, s_inner_min.y + 4), b(s_inner_min.x + kTabW, s_inner_max.y);
		dl->AddRectFilled(a, b, kTabBg);
		dl->AddLine(ImVec2(b.x - 2, a.y), ImVec2(b.x - 2, b.y), IM_COL32(0, 0, 0, 255));
		dl->AddLine(ImVec2(b.x - 1, a.y), ImVec2(b.x - 1, b.y), kBorderLight);
	}

	static void draw_icon(ImDrawList* dl, Icon icon, ImVec2 c, ImU32 col)
	{
		const float th = 2.2f;
		switch (icon)
		{
		case Icon::Aim:
			dl->AddCircle(c, 14.f, col, 40, th);
			dl->AddLine(c + ImVec2(0, -21), c + ImVec2(0, -8), col, th);
			dl->AddLine(c + ImVec2(0, 8), c + ImVec2(0, 21), col, th);
			dl->AddLine(c + ImVec2(-21, 0), c + ImVec2(-8, 0), col, th);
			dl->AddLine(c + ImVec2(8, 0), c + ImVec2(21, 0), col, th);
			dl->AddCircleFilled(c, 2.6f, col);
			break;
		case Icon::Visuals:
		{
			// eye: two arcs, iris and pupil
			const int n = 20;
			for (int s = -1; s <= 1; s += 2)
			{
				dl->PathClear();
				for (int i = 0; i <= n; i++)
				{
					float t = -1.f + 2.f * i / n;
					dl->PathLineTo(c + ImVec2(t * 22.f, s * 11.f * (1.f - t * t)));
				}
				dl->PathStroke(col, 0, th);
			}
			dl->AddCircle(c, 7.5f, col, 28, th);
			dl->AddCircleFilled(c, 3.5f, col);
			break;
		}
		case Icon::World:
		{
			// grenade: body, lever and pin ring
			dl->AddCircle(c + ImVec2(0, 4), 12.f, col, 32, th);
			dl->AddLine(c + ImVec2(-12, 4), c + ImVec2(12, 4), col, 1.4f);
			dl->AddLine(c + ImVec2(0, -8), c + ImVec2(0, 16), col, 1.4f);
			dl->AddRectFilled(c + ImVec2(-5, -14), c + ImVec2(5, -8), col);
			dl->AddLine(c + ImVec2(5, -13), c + ImVec2(14, -6), col, th);
			dl->AddCircle(c + ImVec2(-9, -14), 4.f, col, 16, 1.6f);
			break;
		}
		case Icon::Misc:
		{
			// gear: 8 teeth around a ring
			const int teeth = 8;
			dl->PathClear();
			for (int i = 0; i < teeth * 4; i++)
			{
				float a = (float)i / (teeth * 4) * 6.2831853f;
				float r = (i % 4 < 2) ? 19.f : 14.f;
				dl->PathLineTo(c + ImVec2(cosf(a) * r, sinf(a) * r));
			}
			dl->PathStroke(col, ImDrawFlags_Closed, th);
			dl->AddCircle(c, 6.f, col, 24, th);
			break;
		}
		case Icon::Config:
		{
			// floppy disk
			ImVec2 a = c + ImVec2(-17, -17), b = c + ImVec2(17, 17);
			dl->PathClear();
			dl->PathLineTo(a); dl->PathLineTo(ImVec2(b.x - 6, a.y)); dl->PathLineTo(ImVec2(b.x, a.y + 6));
			dl->PathLineTo(b); dl->PathLineTo(ImVec2(a.x, b.y));
			dl->PathStroke(col, ImDrawFlags_Closed, th);
			dl->AddRect(c + ImVec2(-9, -17), c + ImVec2(8, -6), col, 0.f, 0, 1.8f);
			dl->AddRectFilled(c + ImVec2(2, -15), c + ImVec2(6, -8), col);
			dl->AddRect(c + ImVec2(-11, 3), c + ImVec2(11, 17), col, 0.f, 0, 1.8f);
			break;
		}
		}
	}

	bool tab(Icon icon, bool selected)
	{
		ImGuiWindow* win = ImGui::GetCurrentWindow();
		const ImVec2 a(s_inner_min.x, s_inner_min.y + 4 + kTabTop + s_tab_index * kTabH);
		const ImVec2 b(a.x + kTabW, a.y + kTabH);
		ImGuiID id = win->GetID((int)s_tab_index + 0x7AB);
		ImRect bb(a, b);
		ImGui::ItemSize(ImVec2(0, 0));
		ImGui::ItemAdd(bb, id);
		bool hovered, held;
		bool pressed = ImGui::ButtonBehavior(bb, id, &hovered, &held);
		ImDrawList* dl = s_win_dl;
		if (selected)
		{
			// the selected tab opens into the content: dither instead of the dark column, no right border
			draw_bg(dl, a, ImVec2(b.x, b.y));
			dl->AddLine(ImVec2(a.x, a.y), ImVec2(b.x, a.y), IM_COL32(0, 0, 0, 255));
			dl->AddLine(ImVec2(a.x, a.y + 1), ImVec2(b.x, a.y + 1), kBorderLight);
			dl->AddLine(ImVec2(a.x, b.y - 2), ImVec2(b.x, b.y - 2), IM_COL32(0, 0, 0, 255));
			dl->AddLine(ImVec2(a.x, b.y - 1), ImVec2(b.x, b.y - 1), kBorderLight);
		}
		ImU32 col = selected ? IM_COL32(210, 210, 210, 255) : hovered ? IM_COL32(150, 150, 150, 255) : IM_COL32(90, 90, 90, 255);
		ImVec2 c((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f);
		draw_icon(dl, icon, c + ImVec2(1, 1), IM_COL32(0, 0, 0, 180));
		draw_icon(dl, icon, c, col);
		s_tab_index++;
		return pressed;
	}

	void end_tabs() {}

	void begin_content()
	{
		s_content_min = ImVec2(s_inner_min.x + kTabW, s_inner_min.y);
	}
	void end_content() {}

	bool begin_group(const char* title, int column, float y, float height, float width_override)
	{
		const float w = width_override > 0.f ? width_override : kGroupW;
		const float x = s_content_min.x + (column == 0 ? 19.f : 296.f);
		ImVec2 a(x, s_inner_min.y + y), b(x + w, s_inner_min.y + y + height);
		ImDrawList* dl = s_win_dl;
		dl->AddRect(a, b, kBorderDark);
		dl->AddRect(a + ImVec2(1, 1), b - ImVec2(1, 1), kBorderLight);
		dl->AddRectFilled(a + ImVec2(2, 2), b - ImVec2(2, 2), kGroupBg);
		if (title && title[0] && font_bold)
		{
			ImVec2 ts = font_bold->CalcTextSizeA(font_bold->FontSize, FLT_MAX, 0.f, title);
			ImVec2 tp(a.x + 10.f, a.y - ts.y * 0.5f);
			draw_bg(dl, ImVec2(tp.x - 3, a.y - 1), ImVec2(tp.x + ts.x + 3, a.y + 2));
			text_shadow(dl, font_bold, tp, kTitle, title);
		}
		s_group_inner_min = a + ImVec2(2, 2);
		s_group_inner_max = b - ImVec2(2, 2);

		ImGui::SetCursorScreenPos(s_group_inner_min);
		ImGui::PushStyleColor(ImGuiCol_ChildBg, 0);
		ImGui::PushStyleColor(ImGuiCol_ScrollbarBg, 0);
		ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab, IM_COL32(48, 48, 48, 255));
		ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, IM_COL32(64, 64, 64, 255));
		ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive, IM_COL32(72, 72, 72, 255));
		ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, 5.f);
		ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarRounding, 0.f);
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 10));
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 4));
		char cid[96];
		snprintf(cid, sizeof(cid), "##grp_%s_%d", title ? title : "", column);
		return ImGui::BeginChild(cid, s_group_inner_max - s_group_inner_min, ImGuiChildFlags_AlwaysUseWindowPadding);
	}

	void end_group()
	{
		ImGui::Dummy(ImVec2(0, 6));
		ImGui::EndChild();
		ImGui::PopStyleVar(4);
		ImGui::PopStyleColor(5);
	}

	// Row helpers: everything inside a group is laid out at fixed x offsets like gamesense.
	static constexpr float kCheckX = 18.f, kLabelX = 39.f, kControlX = 39.f, kControlW = 159.f;

	bool checkbox(const char* label, bool* v)
	{
		ImGuiWindow* win = ImGui::GetCurrentWindow();
		if (win->SkipItems) return false;
		ImGuiID id = win->GetID(label);
		const char* end = ImGui::FindRenderedTextEnd(label);
		ImVec2 ts = font_main->CalcTextSizeA(font_main->FontSize, FLT_MAX, 0.f, label, end);
		ImVec2 row = win->DC.CursorPos;
		ImRect bb(row, row + ImVec2(kLabelX + ts.x + 4, 15));
		ImGui::ItemSize(bb.GetSize());
		if (!ImGui::ItemAdd(bb, id)) return false;
		bool hovered, held;
		bool pressed = ImGui::ButtonBehavior(bb, id, &hovered, &held);
		if (pressed) { *v = !*v; ImGui::MarkItemEdited(id); }

		ImDrawList* dl = win->DrawList;
		ImVec2 a = row + ImVec2(kCheckX, 3), b = a + ImVec2(9, 9);
		ImU32 top, bot;
		if (*v) { top = accent; bot = darken(accent, 0.7f); }
		else if (hovered) { top = IM_COL32(86, 86, 86, 255); bot = IM_COL32(61, 61, 61, 255); }
		else { top = IM_COL32(76, 76, 76, 255); bot = IM_COL32(51, 51, 51, 255); }
		dl->AddRectFilledMultiColor(a, b, top, top, bot, bot);
		dl->AddRect(a - ImVec2(1, 1), b + ImVec2(1, 1), kBorderDark);
		if (end != label)
			txt(dl, row + ImVec2(kLabelX, 1), kText, label, end);
		return pressed;
	}

	bool color(const char* id, float* col, bool alpha)
	{
		ImGuiWindow* win = ImGui::GetCurrentWindow();
		if (win->SkipItems) return false;
		// The swatch sits at the right end of the previous row; layout cursor is left untouched.
		ImVec2 prev = win->DC.CursorPosPrevLine;
		float right = ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - 10.f - ImGui::GetStyle().ScrollbarSize;
		ImVec2 a(right - 18.f, prev.y + 3.f);
		ImGuiID gid = win->GetID(id);
		ImRect bb(a, a + ImVec2(18, 9));
		ImGui::ItemAdd(bb, gid);
		bool hovered, held;
		bool pressed = ImGui::ButtonBehavior(bb, gid, &hovered, &held);
		ImU32 c = ImGui::ColorConvertFloat4ToU32(ImVec4(col[0], col[1], col[2], 1.f));
		win->DrawList->AddRectFilledMultiColor(bb.Min, bb.Max, c, c, darken(c, 0.72f), darken(c, 0.72f));
		win->DrawList->AddRect(bb.Min - ImVec2(1, 1), bb.Max + ImVec2(1, 1), kBorderDark);
		char pid[96];
		snprintf(pid, sizeof(pid), "##pick%s", id);
		if (pressed) ImGui::OpenPopup(pid);
		bool changed = false;
		ImGui::SetNextWindowPos(ImVec2(bb.Max.x + 6.f, bb.Min.y), ImGuiCond_Appearing);
		ImGui::SetNextWindowSize(ImVec2(alpha ? 206.f : 186.f, 0.f));
		ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(23, 23, 23, 255));
		ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(10, 10, 10, 255));
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8, 8));
		ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.f);
		ImGui::PushStyleVar(ImGuiStyleVar_ItemInnerSpacing, ImVec2(6, 4));
		if (ImGui::BeginPopup(pid))
		{
			if (font_main) ImGui::PushFont(font_main);
			ImGui::SetNextItemWidth(alpha ? 190.f : 170.f);
			changed = ImGui::ColorPicker4("##cp", col, ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_NoSmallPreview | ImGuiColorEditFlags_NoInputs |
				ImGuiColorEditFlags_PickerHueBar | (alpha ? ImGuiColorEditFlags_AlphaBar : ImGuiColorEditFlags_NoAlpha));
			if (font_main) ImGui::PopFont();
			ImGui::EndPopup();
		}
		ImGui::PopStyleVar(3);
		ImGui::PopStyleColor(2);
		return changed;
	}

	template <typename T>
	static bool slider_impl(const char* label, ImGuiDataType type, T* v, T v_min, T v_max, const char* fmt)
	{
		ImGuiWindow* win = ImGui::GetCurrentWindow();
		if (win->SkipItems) return false;
		ImGuiID id = win->GetID(label);
		const char* end = ImGui::FindRenderedTextEnd(label);
		ImVec2 row = win->DC.CursorPos;
		float label_h = end != label ? 15.f : 0.f;
		ImRect frame(row + ImVec2(kControlX, label_h + 1), row + ImVec2(kControlX + kControlW, label_h + 8));
		ImRect total(row, ImVec2(frame.Max.x, frame.Max.y + 8));
		ImGui::ItemSize(total.GetSize());
		if (!ImGui::ItemAdd(total, id, &frame)) return false;
		bool hovered = ImGui::ItemHoverable(frame, id, ImGuiItemFlags_None);
		if (hovered && ImGui::IsMouseClicked(0)) { ImGui::SetActiveID(id, win); ImGui::FocusWindow(win); }
		bool changed = false;
		if (ImGui::GetActiveID() == id)
		{
			if (ImGui::IsMouseDown(0))
			{
				float t = ImClamp((ImGui::GetIO().MousePos.x - frame.Min.x) / frame.GetWidth(), 0.f, 1.f);
				T nv = (T)(v_min + (v_max - v_min) * t);
				if (type == ImGuiDataType_S32) nv = (T)(int)lroundf((float)v_min + (float)(v_max - v_min) * t);
				if (nv != *v) { *v = nv; changed = true; ImGui::MarkItemEdited(id); }
			}
			else ImGui::ClearActiveID();
		}
		ImDrawList* dl = win->DrawList;
		if (end != label) txt(dl, row + ImVec2(kControlX, 0), kText, label, end);
		bool hot = hovered || ImGui::GetActiveID() == id;
		ImU32 top = hot ? IM_COL32(62, 62, 62, 255) : IM_COL32(52, 52, 52, 255);
		ImU32 bot = hot ? IM_COL32(78, 78, 78, 255) : IM_COL32(68, 68, 68, 255);
		dl->AddRectFilledMultiColor(frame.Min, frame.Max, top, top, bot, bot);
		float t = (float)(*v - v_min) / (float)(v_max - v_min);
		t = ImClamp(t, 0.f, 1.f);
		float gx = frame.Min.x + frame.GetWidth() * t;
		dl->AddRectFilledMultiColor(frame.Min, ImVec2(gx, frame.Max.y), accent, accent, darken(accent, 0.72f), darken(accent, 0.72f));
		dl->AddRect(frame.Min - ImVec2(1, 1), frame.Max + ImVec2(1, 1), kBorderDark);
		char buf[64];
		if (type == ImGuiDataType_S32) snprintf(buf, sizeof(buf), fmt, (int)*v);
		else snprintf(buf, sizeof(buf), fmt, (double)*v);
		if (font_bold)
		{
			ImVec2 ts = font_bold->CalcTextSizeA(font_bold->FontSize, FLT_MAX, 0.f, buf);
			ImVec2 tp(ImClamp(gx - ts.x * 0.5f, frame.Min.x - 2.f, frame.Max.x - ts.x + 2.f), frame.Max.y - 2.f);
			dl->AddText(font_bold, font_bold->FontSize, tp + ImVec2(1, 1), IM_COL32(0, 0, 0, 255), buf);
			dl->AddText(font_bold, font_bold->FontSize, tp, IM_COL32(220, 220, 220, 255), buf);
		}
		return changed;
	}

	bool slider_float(const char* label, float* v, float v_min, float v_max, const char* fmt)
	{
		return slider_impl<float>(label, ImGuiDataType_Float, v, v_min, v_max, fmt);
	}
	bool slider_int(const char* label, int* v, int v_min, int v_max, const char* fmt)
	{
		return slider_impl<int>(label, ImGuiDataType_S32, v, v_min, v_max, fmt);
	}

	bool combo(const char* label, int* current, const char* const items[], int count)
	{
		ImGuiWindow* win = ImGui::GetCurrentWindow();
		if (win->SkipItems) return false;
		ImGuiID id = win->GetID(label);
		const char* end = ImGui::FindRenderedTextEnd(label);
		ImVec2 row = win->DC.CursorPos;
		float label_h = end != label ? 15.f : 0.f;
		ImRect frame(row + ImVec2(kControlX, label_h), row + ImVec2(kControlX + kControlW, label_h + 20));
		ImRect total(row, frame.Max);
		ImGui::ItemSize(total.GetSize());
		if (!ImGui::ItemAdd(total, id, &frame)) return false;
		bool hovered, held;
		bool pressed = ImGui::ButtonBehavior(frame, id, &hovered, &held);
		char pid[96];
		snprintf(pid, sizeof(pid), "##combo%s", label);
		bool open = ImGui::IsPopupOpen(pid);
		ImDrawList* dl = win->DrawList;
		if (end != label) txt(dl, row + ImVec2(kControlX, 0), kText, label, end);
		ImU32 top = (hovered || open) ? IM_COL32(41, 41, 41, 255) : IM_COL32(31, 31, 31, 255);
		ImU32 bot = (hovered || open) ? IM_COL32(46, 46, 46, 255) : IM_COL32(36, 36, 36, 255);
		dl->AddRectFilledMultiColor(frame.Min, frame.Max, top, top, bot, bot);
		dl->AddRect(frame.Min - ImVec2(1, 1), frame.Max + ImVec2(1, 1), kBorderDark);
		const char* preview = (*current >= 0 && *current < count) ? items[*current] : "-";
		txt(dl, frame.Min + ImVec2(8, 3), kText, preview);
		ImVec2 ac(frame.Max.x - 10.f, frame.Min.y + 10.f);
		dl->AddTriangleFilled(ac + ImVec2(-3, -1.5f), ac + ImVec2(3, -1.5f), ac + ImVec2(0, 2.f), IM_COL32(162, 162, 162, 255));
		if (pressed && !open) ImGui::OpenPopup(pid);

		bool changed = false;
		ImGui::SetNextWindowPos(ImVec2(frame.Min.x - 1, frame.Max.y + 1));
		ImGui::SetNextWindowSize(ImVec2(frame.GetWidth() + 2, 0));
		ImGui::PushStyleColor(ImGuiCol_PopupBg, IM_COL32(35, 35, 35, 255));
		ImGui::PushStyleColor(ImGuiCol_Border, IM_COL32(10, 10, 10, 255));
		ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
		ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.f);
		ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));
		if (ImGui::BeginPopup(pid))
		{
			for (int i = 0; i < count; i++)
			{
				ImVec2 p = ImGui::GetCursorScreenPos();
				ImGui::PushID(i);
				bool sel_click = ImGui::InvisibleButton("##it", ImVec2(frame.GetWidth() + 2, 20));
				bool ih = ImGui::IsItemHovered();
				ImGui::PopID();
				ImDrawList* pdl = ImGui::GetWindowDrawList();
				if (ih) pdl->AddRectFilled(p, p + ImVec2(frame.GetWidth() + 2, 20), IM_COL32(28, 28, 28, 255));
				bool cur = (i == *current);
				ImFont* f = cur && font_bold ? font_bold : font_main;
				pdl->AddText(f, f->FontSize, p + ImVec2(9, 4), cur ? accent : kText, items[i]);
				if (sel_click) { *current = i; changed = true; ImGui::CloseCurrentPopup(); }
			}
			ImGui::EndPopup();
		}
		ImGui::PopStyleVar(3);
		ImGui::PopStyleColor(2);
		return changed;
	}

	bool button(const char* label, float width)
	{
		ImGuiWindow* win = ImGui::GetCurrentWindow();
		if (win->SkipItems) return false;
		ImGuiID id = win->GetID(label);
		const char* end = ImGui::FindRenderedTextEnd(label);
		ImVec2 row = win->DC.CursorPos;
		float w = width > 0.f ? width : kControlW;
		ImRect frame(row + ImVec2(kControlX, 0), row + ImVec2(kControlX + w, 25));
		ImGui::ItemSize(ImVec2(frame.Max.x - row.x, 25));
		if (!ImGui::ItemAdd(frame, id)) return false;
		bool hovered, held;
		bool pressed = ImGui::ButtonBehavior(frame, id, &hovered, &held);
		ImDrawList* dl = win->DrawList;
		ImU32 top = held ? IM_COL32(25, 25, 25, 255) : hovered ? IM_COL32(40, 40, 40, 255) : IM_COL32(35, 35, 35, 255);
		ImU32 bot = held ? IM_COL32(30, 30, 30, 255) : hovered ? IM_COL32(30, 30, 30, 255) : IM_COL32(25, 25, 25, 255);
		dl->AddRect(frame.Min - ImVec2(1, 1), frame.Max + ImVec2(1, 1), kBorderDark);
		dl->AddRectFilledMultiColor(frame.Min, frame.Max, top, top, bot, bot);
		dl->AddRect(frame.Min, frame.Max, IM_COL32(50, 50, 50, 255));
		ImFont* f = font_bold ? font_bold : font_main;
		ImVec2 ts = f->CalcTextSizeA(f->FontSize, FLT_MAX, 0.f, label, end);
		dl->AddText(f, f->FontSize, frame.GetCenter() - ts * 0.5f, hovered ? IM_COL32(230, 230, 230, 255) : kText, label, end);
		return pressed;
	}

	static void key_name(int vk, char* out, size_t n)
	{
		switch (vk)
		{
		case 0: snprintf(out, n, "-"); return;
		case VK_LBUTTON: snprintf(out, n, "M1"); return;
		case VK_RBUTTON: snprintf(out, n, "M2"); return;
		case VK_MBUTTON: snprintf(out, n, "M3"); return;
		case VK_XBUTTON1: snprintf(out, n, "M4"); return;
		case VK_XBUTTON2: snprintf(out, n, "M5"); return;
		}
		UINT sc = MapVirtualKeyA(vk, MAPVK_VK_TO_VSC);
		switch (vk) { case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN: case VK_INSERT: case VK_DELETE: case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT: case VK_RMENU: case VK_RCONTROL: sc |= 0x100; }
		char buf[32] = {};
		if (GetKeyNameTextA((LONG)(sc << 16), buf, sizeof(buf)) > 0) snprintf(out, n, "%s", buf);
		else snprintf(out, n, "0x%X", vk);
		for (char* p = out; *p; p++) if (*p >= 'A' && *p <= 'Z') *p = *p - 'A' + 'a';
	}

	bool keybind(const char* id, int* vk)
	{
		ImGuiWindow* win = ImGui::GetCurrentWindow();
		if (win->SkipItems) return false;
		static ImGuiID s_listening = 0;
		ImGuiID gid = win->GetID(id);
		bool listening = s_listening == gid;
		char name[32];
		if (listening) snprintf(name, sizeof(name), "...");
		else { key_name(*vk, name, sizeof(name)); }
		char text[40];
		snprintf(text, sizeof(text), "[%s]", name);
		ImVec2 ts = font_main->CalcTextSizeA(font_main->FontSize, FLT_MAX, 0.f, text);
		ImVec2 prev = win->DC.CursorPosPrevLine;
		float right = ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - 10.f - ImGui::GetStyle().ScrollbarSize;
		ImRect bb(ImVec2(right - ts.x, prev.y + 1.f), ImVec2(right, prev.y + 1.f + ts.y));
		ImGui::ItemAdd(bb, gid);
		bool hovered, held;
		if (ImGui::ButtonBehavior(bb, gid, &hovered, &held)) s_listening = listening ? 0 : gid;
		bool changed = false;
		if (listening)
		{
			for (int k = 1; k < 256; k++)
			{
				if (k == VK_LBUTTON && hovered) continue; // the click that started listening
				if (!(GetAsyncKeyState(k) & 1)) continue;
				if (k == VK_ESCAPE) *vk = 0; else *vk = k;
				s_listening = 0; changed = true;
				break;
			}
		}
		txt(win->DrawList, bb.Min, listening ? accent : (hovered ? IM_COL32(200, 200, 200, 255) : IM_COL32(120, 120, 120, 255)), text);
		return changed;
	}

	void label(const char* text, bool disabled)
	{
		ImGuiWindow* win = ImGui::GetCurrentWindow();
		if (win->SkipItems) return;
		ImVec2 row = win->DC.CursorPos;
		ImVec2 ts = font_main->CalcTextSizeA(font_main->FontSize, FLT_MAX, 0.f, text);
		ImGui::ItemSize(ImVec2(kLabelX + ts.x, 15));
		txt(win->DrawList, row + ImVec2(kLabelX, 1), disabled ? kTextDim : kText, text);
	}

	void spacing(float px) { ImGui::Dummy(ImVec2(0, px)); }
}
